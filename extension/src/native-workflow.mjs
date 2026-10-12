import { canonicalObject } from "./native-session.mjs";
import { validateInput, scopeMatches } from "../../adapter-kit/index.mjs";
export function availableGrant(snapshot, descriptor) {
  if (snapshot.state !== "ready")
    throw new Error("Native host is not connected");
  if (snapshot.reviewTransport !== "available")
    throw new Error("Native review transport is unavailable");
  if (!snapshot.capabilities.includes("text.sha256"))
    throw new Error("Native digest capability is unavailable");
  if (!["available", "partial"].includes(snapshot.grantMetadata))
    throw new Error("Trusted native grant metadata is unavailable");
  const grant = snapshot.grants.find(
    (g) =>
      g.projectId === descriptor.id &&
      g.scope === descriptor.scope.origin + descriptor.scope.path &&
      g.enabled &&
      g.capabilities.includes("text.sha256"),
  );
  if (!grant) throw new Error("No enabled exact native project grant");
  return grant;
}
export function nativeBinding(descriptor, url) {
  const action = descriptor.actions.find(
    (a) =>
      a.id === "text.sha256" &&
      a.effect === "native" &&
      a.reviewRequired &&
      a.requiredGrant === "native.text.sha256",
  );
  const target = descriptor.surfaces.find(
    (s) =>
      s.route === new URL(url).pathname &&
      s.revision === 1 &&
      s.state === "ready" &&
      s.elements.some(
        (e) =>
          e.id === "submitted-data" &&
          e.role === "text" &&
          e.state === "ready" &&
          e.actions.includes("text.sha256"),
      ),
  );
  if (
    !action ||
    action.input.type !== "text" ||
    !target ||
    !descriptor.capabilities.includes("native.text.sha256")
  )
    throw new Error(
      "Current descriptor does not declare the supported native binding",
    );
  return { action, target };
}
export function createNativeRequest(
  descriptor,
  binding,
  grant,
  text,
  requestId,
) {
  if (!scopeMatches(descriptor.scope, binding.url, 0))
    throw new Error("Native request URL is outside its exact scope");
  const { action } = nativeBinding(descriptor, binding.url);
  if (
    grant.projectId !== descriptor.id ||
    grant.scope !== descriptor.scope.origin + descriptor.scope.path ||
    !grant.enabled ||
    !grant.capabilities.includes("text.sha256")
  )
    throw new Error("Native grant binding mismatch");
  if (
    typeof text !== "string" ||
    !text ||
    text.length > Math.min(action.input.maxLength ?? 0, 8192)
  )
    throw new Error(
      "Digest text must contain 1 to 8,192 characters within the declared input bound",
    );
  validateInput(action, text);
  if (
    typeof requestId !== "string" ||
    !/^[0-9a-f-]{36}$/.test(requestId) ||
    !binding.documentId ||
    !Number.isInteger(binding.tabId) ||
    binding.tabId < 0
  )
    throw new Error("Invalid immutable request identity");
  return Object.freeze(
    canonicalObject({
      actionId: "text.sha256",
      adapterVersion: "1",
      documentId: binding.documentId,
      frameId: "0",
      grantGeneration: grant.generation,
      projectId: descriptor.id,
      requestId,
      scope: grant.scope,
      tabId: String(binding.tabId),
      targetId: "submitted-data",
      targetRevision: "1",
      text,
      url: binding.url,
    }),
  );
}
export function nativeRecord(request, outcome) {
  const record = {
    schemaVersion: 1,
    requestId: request.requestId,
    projectId: request.projectId,
    actionId: request.actionId,
    targetId: request.targetId,
    targetRevision: request.targetRevision,
    documentId: request.documentId,
    tabId: request.tabId,
    grantGeneration: request.grantGeneration,
    state: outcome.state,
    updatedAt: new Date().toISOString(),
  };
  for (const key of [
    "pendingId",
    "digest",
    "expiresAt",
    "jobId",
    "phase",
    "result",
    "reason",
    "connectionState",
  ])
    if (outcome[key] !== undefined) record[key] = outcome[key];
  return record;
}
