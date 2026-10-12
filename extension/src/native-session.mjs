export function canonicalObject(value) {
  if (Array.isArray(value)) return value.map(canonicalObject);
  if (value && typeof value === "object")
    return Object.fromEntries(
      Object.keys(value)
        .sort()
        .map((key) => [key, canonicalObject(value[key])]),
    );
  return value;
}
const outcomes = new Set([
  "ready",
  "grants",
  "pending",
  "accepted",
  "running",
  "cancellation-requested",
  "cancellation-accepted",
  "reconciling",
  "interrupted",
  "cancelled",
  "succeeded",
  "failed",
  "expired",
  "declined",
  "invalidated",
  "unknown",
  "rejected",
  "review-unavailable",
]);
const finalStates = new Set([
  "interrupted",
  "cancelled",
  "succeeded",
  "failed",
  "expired",
  "declined",
  "invalidated",
]);
export function terminalNativeState(state) {
  return finalStates.has(state);
}
export function validateNativeReply(reply) {
  if (
    !reply ||
    typeof reply !== "object" ||
    Array.isArray(reply) ||
    reply.version !== 1 ||
    !outcomes.has(reply.state) ||
    JSON.stringify(reply).length > 131072
  )
    throw new TypeError("Incompatible native reply");
  const allowed = [
    "version",
    "state",
    "reason",
    "requestId",
    "pendingId",
    "digest",
    "expiresAt",
    "jobId",
    "result",
    "phase",
    "capabilities",
    "reviewTransport",
    "grants",
    "limit",
    "offset",
    "hasMore",
  ];
  if (Object.keys(reply).some((key) => !allowed.includes(key)))
    throw new TypeError("Unknown native reply field");
  for (const key of [
    "reason",
    "requestId",
    "pendingId",
    "digest",
    "jobId",
    "result",
    "phase",
  ])
    if (
      reply[key] !== undefined &&
      (typeof reply[key] !== "string" || reply[key].length > 2048)
    )
      throw new TypeError("Invalid native reply field");
  if (
    reply.expiresAt !== undefined &&
    (!Number.isSafeInteger(reply.expiresAt) || reply.expiresAt < 0)
  )
    throw new TypeError("Invalid native expiry");
  if (reply.state === "succeeded" && !/^[0-9a-f]{64}$/.test(reply.result ?? ""))
    throw new TypeError("Invalid digest result");
  if (
    reply.reviewTransport !== undefined &&
    !["available", "unavailable"].includes(reply.reviewTransport)
  )
    throw new TypeError("Invalid review transport");
  if (
    reply.capabilities !== undefined &&
    (!Array.isArray(reply.capabilities) ||
      reply.capabilities.length > 64 ||
      reply.capabilities.some(
        (value) => typeof value !== "string" || value.length > 96,
      ))
  )
    throw new TypeError("Invalid capability inventory");
  if (reply.grants !== undefined) {
    if (!Array.isArray(reply.grants) || reply.grants.length > 128)
      throw new TypeError("Invalid native grants");
    for (const grant of reply.grants) {
      if (
        !grant ||
        typeof grant !== "object" ||
        Object.keys(grant).sort().join(",") !==
          "capabilities,enabled,generation,projectId,scope" ||
        typeof grant.projectId !== "string" ||
        grant.projectId.length > 96 ||
        typeof grant.scope !== "string" ||
        grant.scope.length > 2048 ||
        !Number.isSafeInteger(grant.generation) ||
        grant.generation < 1 ||
        grant.generation > 2147483647 ||
        typeof grant.enabled !== "boolean" ||
        !Array.isArray(grant.capabilities) ||
        grant.capabilities.some((x) => x !== "text.sha256")
      )
        throw new TypeError("Invalid native grant");
    }
  }
  if (
    reply.state === "grants" &&
    (!Array.isArray(reply.grants) ||
      !Number.isInteger(reply.limit) ||
      reply.limit < 1 ||
      reply.limit > 32 ||
      !Number.isInteger(reply.offset) ||
      reply.offset < 0 ||
      reply.offset > 1000000 ||
      typeof reply.hasMore !== "boolean" ||
      reply.grants.length > reply.limit)
  )
    throw new TypeError("Invalid grant page");
  return structuredClone(reply);
}
export class NativeSession {
  constructor(factory, lastError = () => "", onChange = (_snapshot) => {}) {
    this.factory = factory;
    this.lastError = lastError;
    this.onChange = onChange;
    this.state = "disconnected";
    this.reviewTransport = "unavailable";
    this.capabilities = [];
    this.grants = [];
    this.grantMetadata = "unavailable";
    this.queue = [];
    this.active = undefined;
    this.port = undefined;
  }
  snapshot() {
    return {
      state: this.state,
      reviewTransport: this.reviewTransport,
      capabilities: structuredClone(this.capabilities),
      grants: structuredClone(this.grants),
      grantMetadata: this.grantMetadata,
      protocolVersion: 1,
    };
  }
  changed() {
    this.onChange(this.snapshot());
  }
  connect() {
    this.disconnect();
    this.state = "connecting";
    this.changed();
    try {
      const port = this.factory();
      this.port = port;
      port.onMessage.addListener((reply) => {
        if (this.port !== port) return;
        const current = this.active;
        if (!current) {
          this.close("incompatible");
          return;
        }
        let validated;
        try {
          validated = validateNativeReply(reply);
          const method = current.envelope.method;
          if (
            method === "grants" &&
            validated.state === "grants" &&
            (validated.offset !== current.envelope.request.offset ||
              validated.limit !== current.envelope.request.limit)
          )
            throw new TypeError("Grant page identity mismatch");
          if (
            (method === "hello" &&
              !["ready", "rejected"].includes(validated.state)) ||
            (method === "grants" &&
              !["grants", "rejected"].includes(validated.state)) ||
            (["submit", "query", "cancel"].includes(method) &&
              ["ready", "grants"].includes(validated.state))
          )
            throw new TypeError("Reply method mismatch");
          if (
            validated.requestId !== undefined &&
            current.envelope.method !== "hello" &&
            validated.requestId !== current.envelope.request.requestId
          )
            throw new TypeError("Reply identity mismatch");
        } catch {
          this.close("incompatible");
          return;
        }
        clearTimeout(current.timer);
        this.active = undefined;
        if (current.envelope.method === "hello") {
          this.state = validated.state === "ready" ? "ready" : "rejected";
          this.reviewTransport = validated.reviewTransport ?? "unavailable";
          this.capabilities = validated.capabilities ?? [];
          this.changed();
        }
        if (validated.state === "review-unavailable") {
          this.reviewTransport = "unavailable";
          this.changed();
        }
        current.resolve(validated);
        this.pump();
      });
      port.onDisconnect.addListener(() => {
        if (this.port !== port) return;
        const error = this.lastError();
        this.close(
          /host.*not found|not registered|specified native messaging host/i.test(
            error,
          )
            ? "absent"
            : "disconnected",
          false,
        );
      });
      this.exchange({ method: "hello", request: {}, version: 1 })
        .then((reply) => {
          if (reply.state === "ready") return this.loadGrants();
        })
        .catch(() => {});
    } catch {
      this.state = "absent";
      this.changed();
    }
    return this.snapshot();
  }
  disconnect() {
    this.close("disconnected");
  }
  async loadGrants() {
    const port = this.port;
    if (this.state !== "ready" || !port) return;
    this.grantMetadata = "loading";
    this.grants = [];
    this.changed();
    const grants = [];
    for (let page = 0; page < 4; page++) {
      const reply = await this.exchange({
        method: "grants",
        request: { limit: 32, offset: page * 32 },
        version: 1,
      });
      if (this.port !== port) return;
      if (reply.state !== "grants") {
        this.grantMetadata = "unavailable";
        this.changed();
        return;
      }
      grants.push(...reply.grants);
      if (!reply.hasMore) {
        this.grants = grants;
        this.grantMetadata = "available";
        this.changed();
        return;
      }
    }
    this.grants = grants;
    this.grantMetadata = "partial";
    this.changed();
  }
  close(state, disconnect = true) {
    const port = this.port;
    this.port = undefined;
    this.state = state;
    this.reviewTransport = "unavailable";
    this.capabilities = [];
    this.grants = [];
    this.grantMetadata = "unavailable";
    if (this.active) {
      clearTimeout(this.active.timer);
      this.active.resolve({
        state: "acknowledgment-lost",
        connectionState: state,
      });
      this.active = undefined;
    }
    for (const item of this.queue.splice(0))
      item.resolve({ state: "not-sent", connectionState: state });
    if (disconnect) port?.disconnect();
    this.changed();
  }
  exchange(envelope, beforeSend) {
    if (
      envelope?.version !== 1 ||
      !["hello", "grants", "submit", "query", "cancel"].includes(
        envelope?.method,
      ) ||
      !envelope.request ||
      typeof envelope.request !== "object" ||
      Array.isArray(envelope.request) ||
      JSON.stringify(envelope).length > 131072
    )
      throw new TypeError("Unsupported native envelope");
    if (!this.port)
      return Promise.resolve({
        state: "not-sent",
        connectionState: this.state,
      });
    const immutable = canonicalObject(structuredClone(envelope));
    return new Promise((resolve) => {
      this.queue.push({ envelope: immutable, resolve, beforeSend });
      this.pump();
    });
  }
  async pump() {
    if (this.active || !this.port || !this.queue.length) return;
    const item = this.queue.shift(),
      port = this.port;
    this.active = item;
    try {
      if (item.beforeSend) await item.beforeSend();
      if (this.port !== port || this.active !== item) return;
      item.timer = setTimeout(() => {
        if (this.active === item) this.close("disconnected");
      }, 10000);
      port.postMessage(item.envelope);
    } catch (error) {
      if (this.active === item) {
        this.active = undefined;
        item.resolve({
          state: "not-sent",
          reason:
            error instanceof Error ? error.message : "Preflight unavailable",
        });
        this.pump();
      }
    }
  }
}
