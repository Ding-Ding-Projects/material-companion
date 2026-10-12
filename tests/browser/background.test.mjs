import { test } from "node:test";
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { runInNewContext } from "node:vm";
import { webcrypto } from "node:crypto";
import { fileURLToPath } from "node:url";
import { build } from "../../extension/node_modules/esbuild/lib/main.js";
const source = await build({
  entryPoints: [
    fileURLToPath(
      new URL("../../extension/src/background.ts", import.meta.url),
    ),
  ],
  bundle: true,
  format: "iife",
  write: false,
  platform: "browser",
});
const descriptor = JSON.parse(
  await readFile(
    new URL("../../fixtures/conformance-project.json", import.meta.url),
    "utf8",
  ),
);
function host(project = descriptor) {
  const events = {},
    outgoing = [],
    store = { scopes: [{ ...project.scope, enabled: true }] };
  let permission = true;
  let executeWait;
  const tab = { id: 7, url: project.scope.origin + project.scope.path };
  const event = (name) => ({
    addListener: (fn) => {
      events[name] = fn;
    },
  });
  const nativePort = {
    onMessage: event("nativeMessage"),
    onDisconnect: event("nativeDisconnect"),
    postMessage: (message) => outgoing.push(message),
    disconnect: () => events.nativeDisconnect?.(),
  };
  const chrome = {
    storage: {
      local: {
        get: async (key) => ({ [key]: store[key] }),
        set: async (data) => Object.assign(store, data),
      },
      onChanged: event("storageChanged"),
    },
    tabs: {
      query: async () => [tab],
      get: async (id) => (id === tab.id ? tab : undefined),
      onUpdated: event("updated"),
      onRemoved: event("removed"),
    },
    permissions: {
      contains: async () => permission,
      onRemoved: event("permissionRemoved"),
      onAdded: event("permissionAdded"),
    },
    scripting: {
      executeScript: async (target) => {
        assert.deepEqual(JSON.parse(JSON.stringify(target.target)), {
          tabId: 7,
          frameIds: [0],
        });
        if (executeWait) await executeWait;
        return [
          { result: JSON.stringify(project), documentId: "document-one" },
        ];
      },
    },
    runtime: {
      id: "test-extension",
      getURL: (path) => "chrome-extension://test-extension/" + path,
      connectNative: () => nativePort,
      onMessage: event("message"),
    },
    sidePanel: { setPanelBehavior: async () => {} },
  };
  runInNewContext(source.outputFiles[0].text, {
    chrome,
    URL,
    crypto: webcrypto,
    structuredClone,
    setTimeout: () => 0,
    clearTimeout: () => {},
    console,
  });
  const sender = {
    id: "test-extension",
    url: "chrome-extension://test-extension/workspace.html",
  };
  const send = (message, customSender = sender) =>
    new Promise((resolve) => {
      if (!events.message(message, customSender, resolve)) resolve("ignored");
    });
  return {
    send,
    events,
    outgoing,
    store,
    tab,
    setExecuteWait: (wait) => {
      executeWait = wait;
    },
    setPermission: (value) => {
      permission = value;
    },
  };
}
test("background rejects page senders and discovers only exact enabled top-frame scope", async () => {
  const h = host();
  assert.equal(
    await h.send(
      { type: "discover" },
      {
        id: "test-extension",
        url: "https://example.github.io/lab/",
        tab: { id: 7 },
      },
    ),
    "ignored",
  );
  assert.equal((await h.send({ type: "discover" })).state, "ready");
  h.tab.url = "https://example.github.io/lab-other/";
  assert.equal((await h.send({ type: "discover" })).state, "out-of-scope");
  h.tab.url = "https://example.github.io/lab/";
  h.setPermission(false);
  assert.equal(
    (await h.send({ type: "discover" })).state,
    "permission-required",
  );
});
test("background navigation invalidates native document and hello cannot imply available review transport", async () => {
  const h = host();
  const d = await h.send({ type: "discover" });
  await h.send({ type: "native-connect" });
  assert.deepEqual(JSON.parse(JSON.stringify(h.outgoing[0])), {
    method: "hello",
    request: {},
    version: 1,
  });
  h.events.nativeMessage({
    version: 1,
    state: "ready",
    capabilities: ["text.sha256"],
    reviewTransport: "unavailable",
  });
  assert.equal(
    (await h.send({ type: "native-state" })).reviewTransport,
    "unavailable",
  );
  assert.equal(
    (
      await h.send({
        type: "native-submit",
        documentId: d.documentId,
        text: "ordinary text",
        grantGeneration: 1,
      })
    ).state,
    "native-review-transport-unavailable",
  );
  h.events.updated(7, { status: "loading" });
  assert.equal(
    (
      await h.send({
        type: "native-submit",
        documentId: d.documentId,
        text: "ordinary text",
        grantGeneration: 1,
      })
    ).state,
    "stale-document",
  );
  assert.ok(
    h.outgoing.every((message) => ["hello", "grants"].includes(message.method)),
  );
});
test("incompatible native protocol keeps its reason after disconnect", async () => {
  const h = host();
  await h.send({ type: "native-connect" });
  h.events.nativeMessage({ version: 2, state: "ready" });
  assert.equal((await h.send({ type: "native-state" })).state, "incompatible");
});
test("late discovery cannot rebind a document after same URL navigation", async () => {
  const h = host();
  let release;
  h.setExecuteWait(
    new Promise((r) => {
      release = r;
    }),
  );
  const discovery = h.send({ type: "discover" });
  await new Promise((r) => setImmediate(r));
  h.events.updated(7, { status: "loading" });
  release();
  assert.equal((await discovery).state, "stale-document");
});
test("native submit rechecks current enabled scope and actual browser permission", async () => {
  const h = host();
  const d = await h.send({ type: "discover" });
  h.store.scopes[0].enabled = false;
  assert.equal(
    (
      await h.send({
        type: "native-submit",
        documentId: d.documentId,
        text: "x",
        grantGeneration: 1,
      })
    ).state,
    "out-of-scope",
  );
  const p = host();
  const pd = await p.send({ type: "discover" });
  p.setPermission(false);
  assert.equal(
    (
      await p.send({
        type: "native-submit",
        documentId: pd.documentId,
        text: "x",
        grantGeneration: 1,
      })
    ).state,
    "permission-required",
  );
});
test("scope or permission changes invalidate cached document identity", async () => {
  for (const event of ["storageChanged", "permissionRemoved"]) {
    const h = host();
    const d = await h.send({ type: "discover" });
    if (event === "storageChanged")
      h.events[event]({ scopes: { newValue: [] } }, "local");
    else h.events[event]({ origins: [descriptor.scope.origin + "/*"] });
    assert.equal(
      (
        await h.send({
          type: "native-submit",
          documentId: d.documentId,
          text: "x",
          grantGeneration: 1,
        })
      ).state,
      "stale-document",
    );
  }
});
test("worker submits only trusted typed binding, queries actual terminal state and stores no text or display mapping", async () => {
  const project = JSON.parse(
      await readFile(
        new URL("../../fixtures/material-system-care.json", import.meta.url),
        "utf8",
      ),
    ),
    h = host(project);
  h.store.vocabulary = {
    schemaVersion: 1,
    entries: { "Text to review": "Display replacement" },
  };
  const d = await h.send({ type: "discover" });
  await h.send({ type: "native-connect" });
  h.events.nativeMessage({
    version: 1,
    state: "ready",
    capabilities: ["text.sha256"],
    reviewTransport: "available",
  });
  await new Promise((r) => setImmediate(r));
  h.events.nativeMessage({
    version: 1,
    state: "grants",
    grants: [
      {
        projectId: project.id,
        scope: project.scope.origin + project.scope.path,
        generation: 3,
        enabled: true,
        capabilities: ["text.sha256"],
      },
    ],
    limit: 32,
    offset: 0,
    hasMore: false,
  });
  await new Promise((r) => setImmediate(r));
  const submitted = h.send({
    type: "native-submit",
    documentId: d.documentId,
    text: "ordinary text",
    grantGeneration: 999,
    entries: h.store.vocabulary.entries,
  });
  await new Promise((r) => setImmediate(r));
  const envelope = h.outgoing.at(-1);
  assert.equal(envelope.method, "submit");
  assert.equal(envelope.request.grantGeneration, 3);
  assert.equal(envelope.request.targetRevision, "1");
  assert.equal("entries" in envelope.request, false);
  h.events.nativeMessage({
    version: 1,
    state: "pending",
    requestId: envelope.request.requestId,
    pendingId: "review-one",
    digest: "a".repeat(64),
    expiresAt: 12345,
  });
  const pending = await submitted;
  assert.equal(pending.record.state, "pending");
  assert.equal("text" in pending.record, false);
  const queried = h.send({
    type: "native-query",
    projectId: project.id,
    requestId: pending.record.requestId,
  });
  await new Promise((r) => setImmediate(r));
  assert.equal(h.outgoing.at(-1).request.requestId, pending.record.requestId);
  h.events.nativeMessage({
    version: 1,
    state: "succeeded",
    jobId: "job-one",
    result: "b".repeat(64),
    phase: "hash-complete",
  });
  const terminal = await queried;
  assert.equal(terminal.record.state, "succeeded");
  assert.equal(terminal.record.result, "b".repeat(64));
  assert.equal(
    JSON.stringify(h.store.nativeRequests).includes("ordinary text"),
    false,
  );
  assert.equal(
    JSON.stringify(h.outgoing).includes("Display replacement"),
    false,
  );
});

test("native submit rejects same-document descriptor changes after discovery", async () => {
  const project = JSON.parse(
      await readFile(
        new URL("../../fixtures/material-system-care.json", import.meta.url),
        "utf8",
      ),
    ),
    h = host(project);
  const d = await h.send({ type: "discover" });
  project.surfaces[0].revision = 2;
  assert.equal(
    (
      await h.send({
        type: "native-submit",
        documentId: d.documentId,
        text: "text",
      })
    ).state,
    "stale-descriptor-or-document",
  );
  assert.equal(h.outgoing.length, 0);
});
