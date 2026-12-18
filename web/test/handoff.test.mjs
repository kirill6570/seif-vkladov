import test from "node:test";
import assert from "node:assert/strict";
import { randomBytes } from "node:crypto";
import { mkdtemp, mkdir, readFile, writeFile, rm } from "node:fs/promises";
import { tmpdir } from "node:os";
import path from "node:path";
import { openPersistence } from "../persistence.mjs";
import { waitForPreviousInstance } from "../startup.mjs";
test(
  "Смена версии: один писатель, временный запрет операций и восстановление последних данных",
  { skip: !process.env.HANDOFF_DATABASE_URL },
  async () => {
    process.env.DATABASE_URL = process.env.HANDOFF_DATABASE_URL;
    const root = await mkdtemp(path.join(tmpdir(), "seif-handoff-")),
      key = randomBytes(32);
    await mkdir(path.join(root, "old"));
    await mkdir(path.join(root, "new"));
    let oldStore,
      newStore,
      pending,
      waiting = false;
    try {
      oldStore = await openPersistence(path.join(root, "old"), key);
      await writeFile(path.join(root, "old", "fixture"), "до обновления");
      await oldStore.save();
      pending = openPersistence(path.join(root, "new"), key, async () => {
        const stop = await waitForPreviousInstance(18789, "127.0.0.1");
        waiting = true;
        return stop;
      });
      for (let i = 0; i < 100 && !waiting; i++)
        await new Promise((r) => setTimeout(r, 20));
      assert.ok(waiting);
      const health = await fetch("http://127.0.0.1:18789/healthz");
      assert.equal(health.status, 200);
      assert.deepEqual(await health.json(), { status: "updating" });
      const blocked = await fetch("http://127.0.0.1:18789/api/deposits/save", {
        method: "POST",
      });
      assert.equal(blocked.status, 503);
      await blocked.text();
      assert.equal(
        await readFile(path.join(root, "old", "fixture"), "utf8"),
        "до обновления",
      );
      await writeFile(
        path.join(root, "old", "fixture"),
        "последнее сохранение",
      );
      await oldStore.save();
      await oldStore.close();
      oldStore = null;
      newStore = await pending;
      assert.equal(
        await readFile(path.join(root, "new", "fixture"), "utf8"),
        "последнее сохранение",
      );
      await assert.rejects(openPersistence(path.join(root, "old"), key));
    } finally {
      if (oldStore) await oldStore.close();
      if (!newStore && pending) newStore = await pending.catch(() => null);
      if (newStore) await newStore.close();
      key.fill(0);
      await rm(root, { recursive: true, force: true });
    }
  },
);
