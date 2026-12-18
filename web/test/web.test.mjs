import test from "node:test";
import assert from "node:assert/strict";
import { mkdtemp, readFile, readdir, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { spawn } from "node:child_process";
import { randomBytes } from "node:crypto";
const root = await mkdtemp(path.join(tmpdir(), "seif-web-test-"));
const disk = await mkdtemp(path.join(tmpdir(), "seif-disk-test-"));
const master = randomBytes(32).toString("hex");
const origin = "http://127.0.0.1:18787";
let child;
const password = "A1" + randomBytes(6).toString("hex");
const adminPassword = "C2" + randomBytes(6).toString("hex");
async function start(withAdmin = true) {
  child = spawn(process.execPath, ["web/server.mjs"], {
    cwd: path.resolve(fileURLToPath(new URL("../..", import.meta.url))),
    env: {
      ...process.env,
      PORT: "18787",
      BANKVAULT_RUNTIME: root,
      BANKVAULT_DISK: disk,
      BANKVAULT_MASTER_KEY: master,
      RENDER: "",
      BANKVAULT_ADMIN_LOGIN: withAdmin ? "Сидоров Сергей Сергеевич" : "",
      BANKVAULT_ADMIN_PASSWORD: withAdmin ? adminPassword : "",
    },
    stdio: "pipe",
  });
  let error = "";
  child.stderr.on("data", (c) => (error += c));
  for (let i = 0; i < 100; i++) {
    if (child.exitCode !== null)
      throw new Error(error || "Не удалось запустить приложение.");
    try {
      if ((await fetch(origin + "/healthz")).ok) return;
    } catch {}
    await new Promise((r) => setTimeout(r, 60));
  }
  throw new Error("Время запуска истекло.");
}
async function stop() {
  if (child?.exitCode === null) {
    const ended = new Promise((r) => child.once("exit", r));
    child.kill("SIGTERM");
    await ended;
  }
}
function client() {
  let cookie = "";
  return {
    async call(route, data, headers = {}) {
      const response = await fetch(origin + "/api/" + route, {
        method: data === undefined ? "GET" : "POST",
        headers: {
          Cookie: cookie,
          Origin: origin,
          "X-Safe-Request": "1",
          "Content-Type": "application/json",
          ...headers,
        },
        body: data === undefined ? undefined : JSON.stringify(data),
      });
      if (response.headers.has("set-cookie"))
        cookie = response.headers.get("set-cookie").split(";")[0];
      return { status: response.status, ...(await response.json()) };
    },
    async auth(route, extra) {
      const c = await this.call("challenge"),
        nums = c.question.match(/\d+/g);
      return this.call(route, {
        ...extra,
        challengeId: c.id,
        answer: String(+nums[0] + +nums[1]),
      });
    },
  };
}
const deposit = {
  owner: "Иванов Иван Иванович",
  product: "Долгосрочный",
  opened: "2026-12-12",
  kopecks: 12345678,
  rateBasisPoints: 1250,
  months: 12,
};
test("Браузерный клиент: доступ, валидация, операции и повторный запуск", async () => {
  try {
    await start(false);
    const download = "/downloads/Seif-Vkladov-Android.apk";
    const home = await (await fetch(origin)).text();
    assert.ok(home.includes(`href="${download}"`));
    const apk = await fetch(origin + download);
    assert.equal(apk.status, 200);
    assert.equal(apk.headers.get("content-type"), "application/vnd.android.package-archive");
    assert.match(apk.headers.get("content-disposition"), /^attachment;/);
    const signedPackage = await readFile(new URL("../public" + download, import.meta.url));
    assert.deepEqual(Buffer.from(await apk.arrayBuffer()), signedPackage);
    const a = client(),
      b = client(),
      admin = client();
    assert.equal((await a.call("deposits")).status, 401);
    assert.equal(
      (await a.auth("register", { login: "Иванов Иван Иванович1", password }))
        .status,
      400,
    );
    assert.equal(
      (await a.auth("register", { login: "Иванов  Иван Иванович", password }))
        .status,
      400,
    );
    assert.equal(
      (await a.auth("register", { login: "Иванов Иван Иванович", password }))
        .status,
      200,
    );
    assert.equal(
      (await a.auth("login", { login: "Иванов Иван Иванович", password }))
        .status,
      200,
    );
    const unauthorizedAdmin = client();
    assert.equal(
      (
        await unauthorizedAdmin.auth("login", {
          login: "Иванов Иван Иванович",
          password,
          admin: true,
        })
      ).status,
      400,
      "Учётная запись пользователя не должна открывать режим администратора",
    );
    assert.equal(
      (
        await unauthorizedAdmin.auth("login", {
          login: "Сидоров Сергей Сергеевич",
          password,
          admin: true,
        })
      ).status,
      400,
      "Пароль пользователя не должен подходить к учётной записи администратора",
    );
    const created = await a.call("deposits/save", { deposit });
    assert.equal(created.status, 200, created.error);
    assert.match(created.account, /^[1-9]\d{19}$/);
    const second = await a.call("deposits/save", {
      deposit: { ...deposit, rateBasisPoints: 4000 },
    });
    assert.equal(second.status, 200);
    assert.notEqual(second.account, created.account);
    assert.equal(
      (await a.call("deposits/delete", { account: second.account })).status,
      200,
    );
    deposit.account = created.account;
    assert.equal((await a.call("deposits/save", { deposit })).status, 400);
    assert.deepEqual((await a.call("deposits")).deposits, [deposit]);
    assert.equal(
      (
        await a.call("deposits/save", {
          deposit: {
            ...deposit,
            account: "40817810000000000002",
            opened: "2026-02-30",
          },
        })
      ).status,
      400,
    );
    assert.equal(
      (
        await a.call("deposits/save", {
          deposit: { ...deposit, owner: "Иван123" },
        })
      ).status,
      400,
    );
    const catalog = await a.call("products");
    assert.ok(catalog.products.includes(deposit.product));
    assert.deepEqual(catalog.terms["Детская копилка"], [0]);
    assert.deepEqual(catalog.terms["Долгосрочный"], [12, 18, 24, 36]);
    for (const [product, months] of [
      ["Срочный", 4],
      ["Накопительный счёт", 0],
      ["Детская копилка", 0],
      ["Долгосрочный", 36],
      [deposit.product, 12],
    ]) {
      const updated = { ...deposit, product, months };
      const r = await a.call("deposits/save", { deposit: updated, edit: true });
      assert.equal(r.status, 200, r.error);
      assert.deepEqual((await a.call("deposits")).deposits, [updated]);
    }
    const junk = "0(*8?:№%?*??:";
    for (const patch of [
      ...Object.keys(deposit).map((key) => ({ [key]: junk })),
      { rateBasisPoints: 0 },
      { rateBasisPoints: 4001 },
      { rateBasisPoints: 20000 },
      { months: 1.1 },
      { kopecks: "100" },
      { account: [deposit.account] },
      { product: "3212крутой" },
      { product: "12345" },
      { product: "Произвольное название" },
      { product: " Накопительный" },
      { product: "" },
      { owner: "123 456 789" },
      { owner: "Иванов Иван" },
      { owner: "Иванов  Иван Иванович" },
      { owner: "Иванов Иван Иванович " },
      { owner: "Иванов Ivаn Иванович" },
      { kopecks: 0 },
      { kopecks: -1 },
      { kopecks: 1000000000001 },
      { rateBasisPoints: 10001 },
      { months: 0 },
      { months: 121 },
      { product: "Детская копилка", months: 3 },
      { product: "Срочный", months: 24 },
      { product: "Долгосрочный", months: 5 },
      { opened: "2026-13-01" },
      { opened: "2025-02-29" },
    ]) {
      const result = await a.call("deposits/save", {
        deposit: { ...deposit, ...patch },
        edit: true,
      });
      assert.equal(result.status, 400, JSON.stringify(patch));
      assert.deepEqual((await a.call("deposits")).deposits, [deposit]);
    }
    assert.equal(
      (
        await a.call(
          "deposits/save",
          { deposit },
          { Origin: "https://attacker.invalid" },
        )
      ).status,
      403,
    );
    assert.equal(
      (await b.auth("register", { login: "Петров Пётр Петрович", password }))
        .status,
      200,
    );
    assert.equal(
      (await b.auth("login", { login: "Петров Пётр Петрович", password }))
        .status,
      200,
    );
    assert.deepEqual((await b.call("deposits")).deposits, []);
    assert.equal(
      (await b.call("deposits/delete", { account: deposit.account })).status,
      400,
    );
    assert.equal((await a.call("me")).user.admin, false);
    await stop();
    await start();
    assert.equal(
      (await a.auth("login", { login: "Иванов Иван Иванович", password }))
        .status,
      200,
    );
    assert.equal(
      (await b.auth("login", { login: "Петров Пётр Петрович", password }))
        .status,
      200,
    );
    assert.equal(
      (
        await admin.auth("login", {
          login: "Сидоров Сергей Сергеевич",
          password: adminPassword,
          admin: true,
        })
      ).status,
      200,
    );
    assert.equal((await admin.call("deposits")).deposits.length, 1);
    assert.equal((await admin.call("deposits/save", { deposit })).status, 400);
    assert.equal(
      (
        await a.call("deposits/save", {
          deposit: { ...deposit, product: "Стабильный доход" },
          edit: true,
        })
      ).status,
      200,
    );
    assert.equal((await a.call("verify", {})).status, 200);
    await a.call("logout", {});
    assert.equal((await a.call("deposits")).status, 401);
    await stop();
    const active = (
      await readFile(path.join(disk, "data/store.security/active"), "utf8")
    ).trim();
    const version = path.join(disk, "data/store.versions", active);
    const names = await readdir(version, { recursive: true });
    const files = names.filter((name) => name.endsWith("deposits.bin"));
    assert.ok(files.length);
    for (const file of files) {
      const bytes = await readFile(path.join(version, file));
      assert.ok(!bytes.includes(Buffer.from(deposit.account)));
      assert.ok(!bytes.includes(Buffer.from(deposit.owner)));
    }
    await rm(root, { recursive: true, force: true });
    await start();
    const again = client();
    const loginResult = await again.auth("login", {
      login: "Иванов Иван Иванович",
      password,
    });
    assert.equal(loginResult.status, 200, loginResult.error);
    const rows = (await again.call("deposits")).deposits;
    assert.equal(rows.length, 1);
    assert.equal(rows[0].product, "Стабильный доход");
    assert.equal(rows[0].kopecks, deposit.kopecks);
    const current = (
      await readFile(path.join(disk, "data/store.security/active"), "utf8")
    ).trim();
    const directory = path.join(disk, "data/store.versions", current);
    const originals = new Map();
    try {
      for (const name of files) {
        const file = path.join(directory, name);
        const data = await readFile(file);
        originals.set(file, Buffer.from(data));
        data[data.length - 1] ^= 1;
        await writeFile(file, data);
      }
      const damaged = await again.call("deposits");
      assert.equal(damaged.status, 400);
      assert.match(damaged.error, /целостность/);
    } finally {
      for (const [file, data] of originals) await writeFile(file, data);
    }
    assert.deepEqual((await again.call("deposits")).deposits, rows);
    const recovery = await again.call("recovery", { password });
    assert.match(recovery.recovery, /^[0-9a-f]{64}$/);
    const nextPassword = "C3" + randomBytes(6).toString("hex");
    assert.equal(
      (
        await again.auth("restore", {
          login: "Иванов Иван Иванович",
          password: nextPassword,
          recovery: recovery.recovery,
        })
      ).status,
      200,
    );
    assert.equal(
      (
        await again.auth("login", {
          login: "Иванов Иван Иванович",
          password: nextPassword,
        })
      ).status,
      200,
    );
    assert.equal(
      (
        await again.call("password", {
          current: nextPassword,
          password: nextPassword,
        })
      ).status,
      400,
    );
    assert.equal(
      (await again.call("deposits/delete", { account: deposit.account }))
        .status,
      200,
    );
    assert.deepEqual((await again.call("deposits")).deposits, []);
  } finally {
    await stop();
    await rm(disk, { recursive: true, force: true });
    await rm(root, { recursive: true, force: true });
  }
});
