import test from "node:test";
import assert from "node:assert/strict";
import {
  defaults,
  validPreferences,
  safeRegex,
} from "../../website/src/preferences.ts";
test("preference schema rejects corrupt values and unknown locale", () => {
  assert(validPreferences(defaults));
  for (const patch of [
    { version: 2 },
    { language: "fr" },
    { theme: "auto" },
    { englishFunny: 0 },
    { cantoneseFunny: 6 },
    { emojis: "true" },
    { reducedMotion: 1 },
  ])
    assert.equal(validPreferences({ ...defaults, ...patch }), false);
  assert.equal(validPreferences(null), false);
});
test("regex accepts bounded literal/group/anchor search and rejects expensive constructions", () => {
  assert(safeRegex("^(?:guide|privacy)$", "i").test("GUIDE"));
  assert(safeRegex("desktop.*", "i").test("Desktop workspace"));
  for (const p of [
    "(a+)+",
    "(a|aa)+",
    "(?=a)a",
    "(a)\\1",
    "a*a*",
    "a{10000}",
    "x".repeat(257),
    "[",
  ])
    assert.throws(() => safeRegex(p, "i"));
  assert.throws(() => safeRegex("a", "g"));
});
