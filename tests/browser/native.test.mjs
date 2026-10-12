import { test } from "node:test";
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import {
  NativeSession,
  validateNativeReply,
} from "../../extension/src/native-session.mjs";
import {
  availableGrant,
  createNativeRequest,
  nativeRecord,
} from "../../extension/src/native-workflow.mjs";
const descriptor = JSON.parse(
  await readFile(
    new URL("../../fixtures/material-system-care.json", import.meta.url),
    "utf8",
  ),
);
const grant = {
  projectId: descriptor.id,
  scope: descriptor.scope.origin + descriptor.scope.path,
  generation: 2,
  enabled: true,
  capabilities: ["text.sha256"],
};
function transport() {
  const sent = [],
    ports = [];
  const factory = () => {
    const listeners = {};
    const port = {
      postMessage: (value) => sent.push(structuredClone(value)),
      disconnect: () => listeners.disconnect?.(),
      onMessage: {
        addListener: (fn) => {
          listeners.message = fn;
        },
      },
      onDisconnect: {
        addListener: (fn) => {
          listeners.disconnect = fn;
        },
      },
      reply: (value) => listeners.message({ ...value, version: 1 }),
      drop: () => listeners.disconnect(),
    };
    ports.push(port);
    return port;
  };
  return { session: new NativeSession(factory), sent, ports };
}
async function ready(t) {
  t.session.connect();
  t.ports.at(-1).reply({
    state: "ready",
    capabilities: ["text.sha256"],
    reviewTransport: "available",
  });
  await Promise.resolve();
  t.ports.at(-1).reply({
    state: "grants",
    grants: [grant],
    limit: 32,
    offset: 0,
    hasMore: false,
  });
  await Promise.resolve();
}
test("hello connection and actual grants are distinct from approval or execution", async () => {
  const t = transport();
  await ready(t);
  assert.equal(t.session.snapshot().state, "ready");
  assert.equal(t.session.snapshot().grantMetadata, "available");
  assert.deepEqual(
    t.sent.map((e) => e.method),
    ["hello", "grants"],
  );
  assert.equal(availableGrant(t.session.snapshot(), descriptor).generation, 2);
  t.session.disconnect();
});
test("native replies without requestId correlate through one ordered outstanding exchange", async () => {
  const t = transport();
  await ready(t);
  const first = t.session.exchange({
      version: 1,
      method: "query",
      request: { projectId: descriptor.id, requestId: "one" },
    }),
    second = t.session.exchange({
      version: 1,
      method: "cancel",
      request: { projectId: descriptor.id, requestId: "two" },
    });
  assert.equal(t.sent.at(-1).request.requestId, "one");
  t.ports.at(-1).reply({
    state: "accepted",
    jobId: "job-one",
    result: "",
    phase: "accepted-no-effects",
  });
  assert.equal((await first).state, "accepted");
  assert.equal(t.sent.at(-1).request.requestId, "two");
  t.ports.at(-1).reply({
    state: "cancellation-requested",
    jobId: "job-two",
    phase: "cancel-requested",
  });
  assert.equal((await second).state, "cancellation-requested");
  t.session.disconnect();
});
test("lost acknowledgment preserves request identity for reconnect query and immutable same-ID retry", async () => {
  const t = transport();
  await ready(t);
  const request = { projectId: descriptor.id, requestId: "same-request" };
  const exchange = t.session.exchange({ version: 1, method: "query", request });
  request.requestId = "mutated";
  assert.equal(t.sent.at(-1).request.requestId, "same-request");
  t.ports.at(-1).drop();
  assert.equal((await exchange).state, "acknowledgment-lost");
  await ready(t);
  const query = t.session.exchange({
    version: 1,
    method: "query",
    request: { projectId: descriptor.id, requestId: "same-request" },
  });
  t.ports.at(-1).reply({
    state: "pending",
    requestId: "same-request",
    pendingId: "pending-one",
  });
  assert.equal((await query).pendingId, "pending-one");
  t.session.disconnect();
});
test("wrong reply identity and unsupported version never become success", async () => {
  const t = transport();
  await ready(t);
  const exchange = t.session.exchange({
    version: 1,
    method: "query",
    request: { projectId: descriptor.id, requestId: "one" },
  });
  t.ports.at(-1).reply({ state: "pending", requestId: "another" });
  assert.equal((await exchange).state, "acknowledgment-lost");
  assert.equal(t.session.snapshot().state, "incompatible");
  assert.throws(() => validateNativeReply({ version: 2, state: "ready" }));
  assert.throws(() =>
    validateNativeReply({
      version: 1,
      state: "succeeded",
      result: "not-a-digest",
    }),
  );
});
test("native request binds descriptor capability revision and trusted grant, never presentation entries", () => {
  const binding = { documentId: "document-one", tabId: 7, url: grant.scope };
  const request = createNativeRequest(
    descriptor,
    binding,
    grant,
    "ordinary text",
    "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa",
  );
  assert.ok(Object.isFrozen(request));
  assert.equal(request.grantGeneration, 2);
  assert.equal(request.targetRevision, "1");
  const mapped = {
    schemaVersion: 1,
    entries: { "Text to review": "Local display" },
  };
  const metadata = nativeRecord(request, {
    state: "pending",
    pendingId: "pending-one",
  });
  assert.equal("text" in metadata, false);
  assert.equal("entries" in request, false);
  assert.equal(
    JSON.stringify(metadata).includes(mapped.entries["Text to review"]),
    false,
  );
  for (const mutate of [
    (p) => (p.capabilities = []),
    (p) => (p.surfaces[0].revision = 2),
    (p) => (p.actions.find((a) => a.id === "text.sha256").effect = "local"),
    (p) =>
      (p.surfaces[0].elements.find((e) => e.id === "submitted-data").state =
        "stale"),
  ]) {
    const changed = structuredClone(descriptor);
    mutate(changed);
    assert.throws(() =>
      createNativeRequest(
        changed,
        binding,
        grant,
        "text",
        "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa",
      ),
    );
  }
  assert.throws(() =>
    createNativeRequest(
      descriptor,
      binding,
      { ...grant, enabled: false },
      "text",
      "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa",
    ),
  );
});
