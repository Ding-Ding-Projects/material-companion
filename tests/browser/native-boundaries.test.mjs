import { test } from "node:test";
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import {
  NativeSession,
  validateNativeReply,
  terminalNativeState,
} from "../../extension/src/native-session.mjs";
import {
  createNativeRequest,
  availableGrant,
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
const binding = { documentId: "document-one", tabId: 7, url: grant.scope };
test("typed native binding rejects wrong origin route input type and stale grant", () => {
  for (const changed of [
    { ...binding, url: "https://evil.test/material-system-care/" },
    { ...binding, url: grant.scope + "another/" },
    { ...binding, url: grant.scope + "%2e%2e/" },
  ])
    assert.throws(() =>
      createNativeRequest(
        descriptor,
        changed,
        grant,
        "text",
        "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa",
      ),
    );
  const p = structuredClone(descriptor);
  p.actions.find((a) => a.id === "text.sha256").input = {
    type: "boolean",
    maxLength: 8192,
  };
  assert.throws(() =>
    createNativeRequest(
      p,
      binding,
      grant,
      "text",
      "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa",
    ),
  );
  assert.throws(() =>
    availableGrant(
      {
        state: "ready",
        reviewTransport: "available",
        capabilities: ["text.sha256"],
        grantMetadata: "available",
        grants: [{ ...grant, enabled: false }],
      },
      descriptor,
    ),
  );
});
test("native exchange rejects approval and private-presentation transport methods", () => {
  const session = new NativeSession(() => {});
  for (const method of ["approve", "review", "presentation"])
    assert.throws(() => session.exchange({ method, request: {}, version: 1 }));
});
test("native restart and cancellation states retain their actual meaning", () => {
  for (const state of ["interrupted", "reconciling", "cancellation-accepted"])
    assert.equal(
      validateNativeReply({
        version: 1,
        state,
        jobId: "job-one",
        result: "",
        phase: "restart-reconciliation-required",
      }).state,
      state,
    );
  assert.equal(terminalNativeState("interrupted"), true);
  assert.equal(terminalNativeState("cancellation-requested"), false);
  assert.equal(terminalNativeState("accepted"), false);
});
