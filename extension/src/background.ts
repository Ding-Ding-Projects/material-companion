import {
  canonicalScope,
  scopeMatches,
  validateProject,
} from "../../adapter-kit/index.mjs";
import { OperationLedger } from "./operations.mjs";
import { NativeSession, terminalNativeState } from "./native-session.mjs";
import {
  availableGrant,
  createNativeRequest,
  nativeRecord,
} from "./native-workflow.mjs";
const operationLedger = new OperationLedger(chrome.storage.local);
const HOST = "org.material_companion.host";
const requests = new Map<string, { request: any; document: any }>();
let recordWrites = Promise.resolve();
const nativeSession = new NativeSession(
  () => chrome.runtime.connectNative(HOST),
  () => chrome.runtime.lastError?.message ?? "",
  (snapshot) => {
    visibleSnapshot(snapshot).then((visible) =>
      chrome.runtime
        .sendMessage?.({ type: "native-status-changed", snapshot: visible })
        ?.catch(() => {}),
    );
  },
);
async function visibleSnapshot(snapshot = nativeSession.snapshot()) {
  const enabled = (await scopes()).filter((scope: any) => scope.enabled);
  return {
    ...snapshot,
    grants: snapshot.grants.filter((grant: any) =>
      enabled.some((scope: any) => grant.scope === scope.origin + scope.path),
    ),
  };
}
async function requestRecords() {
  const records = (await chrome.storage.local.get("nativeRequests"))
    .nativeRequests;
  return Array.isArray(records) ? records.slice(-100) : [];
}
async function persistRequest(request: any, outcome: any) {
  const record = nativeRecord(request, outcome);
  const write = recordWrites.then(async () => {
    const records = await requestRecords();
    const prior = records.find(
      (r: any) =>
        r.requestId === record.requestId && r.projectId === record.projectId,
    );
    const final = prior && terminalNativeState(prior.state) ? prior : record;
    const next = records
      .filter(
        (r: any) =>
          r.requestId !== record.requestId || r.projectId !== record.projectId,
      )
      .concat(final)
      .slice(-100);
    await chrome.storage.local.set({ nativeRequests: next });
    return final;
  });
  recordWrites = write.then(
    () => {},
    () => {},
  );
  return write;
}
async function currentDocument(documentId: string) {
  const entry = [...documents.entries()].find(
    ([, value]) => value.id === documentId,
  );
  const tab = entry ? await chrome.tabs.get(entry[0]) : undefined,
    doc = entry?.[1];
  if (!doc || doc.id !== documentId || doc.url !== tab?.url)
    throw new Error("stale-document");
  const authorization = authorizationGeneration;
  const permission = await liveScope(tab!.url!);
  if (permission.state !== "ready") {
    documents.delete(tab!.id!);
    throw new Error(permission.state);
  }
  if (
    documents.get(tab!.id!) !== doc ||
    authorizationGeneration !== authorization ||
    permission.scope.origin !== doc.descriptor.scope.origin ||
    permission.scope.path !== doc.descriptor.scope.path
  )
    throw new Error("stale-document");
  const reads = await chrome.scripting.executeScript({
    target: { tabId: tab!.id!, frameIds: [0] },
    func: () => {
      const node = document.querySelector(
        'script[type="application/json"][data-material-companion]',
      );
      const text = node?.textContent ?? "";
      return text.length <= 131072 ? text : null;
    },
  });
  const current = reads[0];
  if (
    documents.get(tab!.id!) !== doc ||
    authorizationGeneration !== authorization ||
    current?.documentId !== doc.id ||
    !current.result ||
    JSON.stringify(validateProject(JSON.parse(current.result))) !==
      JSON.stringify(doc.descriptor)
  )
    throw new Error("stale-descriptor-or-document");
  return { doc, tab };
}
const documents = new Map<
  number,
  { id: string; url: string; descriptor: any }
>();
const navigationBindings = new Map<number, object>();
let authorizationGeneration = 0;
function invalidateAllDocuments() {
  authorizationGeneration++;
  documents.clear();
  navigationBindings.clear();
}
async function liveScope(url: string) {
  const scope = (await scopes()).find(
    (s: any) => s.enabled && scopeMatches(s, url, 0),
  );
  if (!scope) return { state: "out-of-scope" };
  if (!(await chrome.permissions.contains({ origins: [scope.origin + "/*"] })))
    return { state: "permission-required" };
  return { state: "ready", scope };
}
async function scopes() {
  return (await chrome.storage.local.get("scopes")).scopes ?? [];
}
async function active(tabId?: number) {
  return Number.isInteger(tabId) && tabId! >= 0
    ? chrome.tabs.get(tabId!)
    : (await chrome.tabs.query({ active: true, currentWindow: true }))[0];
}
async function discover(tabId?: number) {
  const tab = await active(tabId);
  if (!tab?.id || !tab.url) return { state: "unsupported-page" };
  const binding = navigationBindings.get(tab.id) ?? {};
  navigationBindings.set(tab.id, binding);
  const authorization = authorizationGeneration;
  const permission = await liveScope(tab.url);
  if (permission.state !== "ready")
    return { state: permission.state, url: tab.url };
  const permitted = permission.scope;
  try {
    const results = await chrome.scripting.executeScript({
      target: { tabId: tab.id, frameIds: [0] },
      func: () => {
        const node = document.querySelector(
          'script[type="application/json"][data-material-companion]',
        );
        if (!node) return null;
        const text = node.textContent ?? "";
        return text.length <= 131072 ? text : null;
      },
    });
    if (
      navigationBindings.get(tab.id) !== binding ||
      authorizationGeneration !== authorization
    )
      return { state: "stale-document" };
    const current = await chrome.tabs.get(tab.id);
    if (
      current?.id !== tab.id ||
      current.url !== tab.url ||
      navigationBindings.get(tab.id) !== binding ||
      authorizationGeneration !== authorization
    )
      return { state: "stale-document" };
    const result = results[0];
    if (!result?.result) return { state: "descriptor-absent", url: tab.url };
    const descriptor = validateProject(JSON.parse(result.result));
    if (
      descriptor.scope.origin !== permitted.origin ||
      descriptor.scope.path !== permitted.path
    )
      return { state: "descriptor-scope-mismatch", url: tab.url };
    if (!result.documentId) return { state: "document-identity-unavailable" };
    const id = result.documentId;
    documents.set(tab.id, { id, url: tab.url, descriptor });
    return {
      state: "ready",
      url: tab.url,
      documentId: id,
      tabId: tab.id,
      descriptor,
    };
  } catch {
    return { state: "descriptor-invalid", url: tab.url };
  }
}
chrome.tabs.onUpdated.addListener((id, change) => {
  if (change.status === "loading" || change.url) {
    documents.delete(id);
    navigationBindings.delete(id);
  }
});
chrome.tabs.onRemoved.addListener((id) => {
  documents.delete(id);
  navigationBindings.delete(id);
});
chrome.storage.onChanged.addListener((changes, area) => {
  if (area === "local" && changes.scopes) invalidateAllDocuments();
});
chrome.permissions.onRemoved.addListener(invalidateAllDocuments);
chrome.permissions.onAdded.addListener(invalidateAllDocuments);
chrome.sidePanel
  .setPanelBehavior({ openPanelOnActionClick: true })
  .catch(() => {});
chrome.runtime.onMessage.addListener((message, sender, respond) => {
  if (
    sender.id !== chrome.runtime.id ||
    sender.tab ||
    !sender.url?.startsWith(chrome.runtime.getURL(""))
  )
    return false;
  (async () => {
    if (message?.type === "discover") return discover(message.tabId);
    if (message?.type === "operation-update")
      return { operations: await operationLedger.update(message.operation) };
    if (message?.type === "native-state") return visibleSnapshot();
    if (message?.type === "native-connect") {
      nativeSession.connect();
      return visibleSnapshot();
    }
    if (message?.type === "scope-save") {
      const scope = canonicalScope(message.origin, message.path);
      const list = await scopes();
      const index = list.findIndex(
        (s: any) => s.origin === scope.origin && s.path === scope.path,
      );
      const item = { ...scope, enabled: message.enabled === true };
      if (index < 0) list.push(item);
      else list[index] = item;
      if (list.length > 64) throw new Error("Scope limit reached");
      invalidateAllDocuments();
      await chrome.storage.local.set({ scopes: list });
      return { state: "saved" };
    }
    if (message?.type === "scope-list") return { scopes: await scopes() };
    if (message?.type === "native-records")
      return { records: await requestRecords() };
    if (message?.type === "native-submit") {
      let bound;
      try {
        bound = await currentDocument(message.documentId);
      } catch (error) {
        return {
          state: error instanceof Error ? error.message : "stale-document",
        };
      }
      const snapshot = nativeSession.snapshot();
      if (snapshot.state !== "ready") return { state: snapshot.state };
      if (snapshot.reviewTransport !== "available")
        return { state: "native-review-transport-unavailable" };
      let request;
      try {
        const grant = availableGrant(snapshot, bound.doc.descriptor);
        request = createNativeRequest(
          bound.doc.descriptor,
          {
            documentId: bound.doc.id,
            tabId: bound.tab!.id!,
            url: bound.doc.url,
          },
          grant,
          message.text,
          crypto.randomUUID(),
        );
      } catch (error) {
        return {
          state: "missing-grant-or-capability",
          reason:
            error instanceof Error
              ? error.message
              : "Native binding unavailable",
        };
      }
      if (requests.size >= 100) requests.delete(requests.keys().next().value!);
      requests.set(request.requestId, { request, document: bound.doc });
      await persistRequest(request, { state: "submitting" });
      const outcome = await nativeSession.exchange(
        { method: "submit", request, version: 1 },
        async () => {
          const current = await currentDocument(request.documentId);
          if (current.doc !== bound.doc) throw new Error("stale-document");
          const grant = availableGrant(
            nativeSession.snapshot(),
            current.doc.descriptor,
          );
          if (grant.generation !== request.grantGeneration)
            throw new Error("grant-changed");
        },
      );
      return { record: await persistRequest(request, outcome) };
    }
    if (
      ["native-query", "native-cancel", "native-retry"].includes(message?.type)
    ) {
      const records = await requestRecords(),
        record = records.find(
          (r: any) =>
            r.requestId === message.requestId &&
            r.projectId === message.projectId,
        );
      if (!record) return { state: "unknown-local-request" };
      if (nativeSession.snapshot().state !== "ready")
        return { state: nativeSession.snapshot().state, record };
      const retained = requests.get(record.requestId);
      const method =
        message.type === "native-query"
          ? "query"
          : message.type === "native-cancel"
            ? "cancel"
            : "submit";
      if (method === "submit" && !retained)
        return { state: "input-not-retained-query-only", record };
      const request =
        method === "submit"
          ? retained!.request
          : { projectId: record.projectId, requestId: record.requestId };
      const beforeSend =
        method === "submit"
          ? async () => {
              const current = await currentDocument(
                retained!.request.documentId,
              );
              if (current.doc !== retained!.document)
                throw new Error("stale-document");
              const grant = availableGrant(
                nativeSession.snapshot(),
                current.doc.descriptor,
              );
              if (grant.generation !== retained!.request.grantGeneration)
                throw new Error("grant-changed");
            }
          : undefined;
      const outcome = await nativeSession.exchange(
        { method, request, version: 1 },
        beforeSend,
      );
      const identity = retained?.request ?? record;
      return { record: await persistRequest(identity, outcome) };
    }
    throw new Error("Unsupported request");
  })().then(respond, () => respond({ state: "invalid-request" }));
  return true;
});
