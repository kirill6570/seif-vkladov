import fs from "node:fs/promises";
import path from "node:path";
import {
  createCipheriv,
  createDecipheriv,
  hkdfSync,
  randomBytes,
} from "node:crypto";
export function seal(bytes, key) {
  const nonce = randomBytes(12),
    cipher = createCipheriv("aes-256-gcm", key, nonce);
  cipher.setAAD(Buffer.from("seif-web-snapshot-v1"));
  const encrypted = Buffer.concat([cipher.update(bytes), cipher.final()]);
  return Buffer.concat([nonce, cipher.getAuthTag(), encrypted]);
}
export function unseal(bytes, key) {
  const cipher = createDecipheriv("aes-256-gcm", key, bytes.subarray(0, 12));
  cipher.setAAD(Buffer.from("seif-web-snapshot-v1"));
  cipher.setAuthTag(bytes.subarray(12, 28));
  return Buffer.concat([cipher.update(bytes.subarray(28)), cipher.final()]);
}
export async function openPersistence(root, master, onWait) {
  if (!process.env.DATABASE_URL) {
    if (process.env.RENDER)
      throw new Error("Для Render необходимо подключить PostgreSQL.");
    return { save: async () => {}, close: async () => {} };
  }
  const { Client } = await import("pg");
  const client = new Client({ connectionString: process.env.DATABASE_URL });
  await client.connect();
  let stopWaiting;
  try {
    for (let attempt = 0; ; ++attempt) {
      const lock = await client.query(
        "SELECT pg_try_advisory_lock(734981265) AS locked",
      );
      if (lock.rows[0].locked) break;
      if (!onWait || attempt >= 480)
        throw new Error(
          "Другой экземпляр приложения уже использует хранилище.",
        );
      if (!stopWaiting) {
        const current = await client.query(
          "SELECT payload FROM seif_web_state WHERE id=1",
        );
        if (current.rows.length) {
          const checkKey = Buffer.from(
            hkdfSync(
              "sha256",
              master,
              Buffer.from("seif-vkladov"),
              Buffer.from("web-snapshot"),
              32,
            ),
          );
          try {
            JSON.parse(unseal(current.rows[0].payload, checkKey));
          } finally {
            checkKey.fill(0);
          }
        }
        stopWaiting = await onWait();
      }
      await new Promise((resolve) => setTimeout(resolve, 250));
    }
  } catch (error) {
    if (stopWaiting) await stopWaiting();
    await client.end();
    throw error;
  }
  if (stopWaiting) await stopWaiting();
  await client.query(
    "CREATE TABLE IF NOT EXISTS seif_web_state (id integer PRIMARY KEY CHECK (id=1), payload bytea NOT NULL, updated_at timestamptz NOT NULL DEFAULT now())",
  );
  const key = Buffer.from(
    hkdfSync(
      "sha256",
      master,
      Buffer.from("seif-vkladov"),
      Buffer.from("web-snapshot"),
      32,
    ),
  );
  const existing = await client.query(
    "SELECT payload FROM seif_web_state WHERE id=1",
  );
  if (existing.rows.length) {
    const entries = JSON.parse(unseal(existing.rows[0].payload, key));
    if (!Array.isArray(entries) || entries.length > 20000)
      throw new Error("Повреждённое хранилище.");
    await fs.rm(root, { recursive: true, force: true });
    await fs.mkdir(root, { recursive: true, mode: 0o700 });
    for (const [name, base64] of entries) {
      if (
        typeof name !== "string" ||
        name.startsWith("/") ||
        name.split("/").some((p) => !p || p === "." || p === "..") ||
        name.includes("\\") ||
        typeof base64 !== "string"
      )
        throw new Error("Недопустимый путь в хранилище.");
      const target = path.join(root, name);
      await fs.mkdir(path.dirname(target), { recursive: true, mode: 0o700 });
      await fs.writeFile(target, Buffer.from(base64, "base64"), {
        mode: 0o600,
      });
    }
  }
  async function collect(folder, prefix = "") {
    let result = [];
    for (const entry of await fs.readdir(folder, { withFileTypes: true })) {
      if (entry.name === ".session.lock") continue;
      const relative = prefix + entry.name,
        target = path.join(folder, entry.name);
      if (entry.isDirectory())
        result.push(...(await collect(target, relative + "/")));
      else if (entry.isFile())
        result.push([relative, (await fs.readFile(target)).toString("base64")]);
      else throw new Error("Неожиданный тип файла в хранилище.");
    }
    return result;
  }
  return {
    async save() {
      const data = Buffer.from(JSON.stringify(await collect(root)));
      if (data.length > 32 * 1024 * 1024)
        throw new Error("Достигнут размер демонстрационного хранилища.");
      await client.query(
        "INSERT INTO seif_web_state(id,payload) VALUES(1,$1) ON CONFLICT(id) DO UPDATE SET payload=$1, updated_at=now()",
        [seal(data, key)],
      );
    },
    close: () => client.end(),
  };
}
