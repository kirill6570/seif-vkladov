import http from "node:http";
import { clientIp } from "./client-ip.mjs";
import fs from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";
import {
  randomBytes,
  randomInt,
  timingSafeEqual,
  createHash,
} from "node:crypto";
import { spawn } from "node:child_process";
import { request, decodeDeposit, encodeDeposit } from "./ipc.mjs";
import { once } from "node:events";

process.umask(0o077);
const directory = path.dirname(fileURLToPath(import.meta.url));
const runtime = path.resolve(
  process.env.BANKVAULT_RUNTIME || path.join(directory, "../.web-runtime"),
);
const disk = process.env.BANKVAULT_DISK;
if (process.env.RENDER && !disk)
  throw new Error("Подключите постоянный диск и задайте BANKVAULT_DISK.");
if (disk) {
  if (!path.isAbsolute(disk) || !(await fs.lstat(disk)).isDirectory())
    throw new Error("Не найден каталог хранения файлов.");
  if (process.env.RENDER) {
    const mounts = await fs.readFile("/proc/self/mountinfo", "utf8");
    if (
      !mounts
        .split("\n")
        .some((line) => line.split(" ")[4] === path.resolve(disk))
    )
      throw new Error("Постоянный диск не подключён. Запуск остановлен.");
  }
}
await fs.mkdir(runtime, { recursive: true, mode: 0o700 });
const durable = path.join(disk || runtime, "data");
const root = path.join(durable, "store"),
  socketPath = path.join(runtime, "service.sock");
await fs.mkdir(root, { recursive: true, mode: 0o700 });
const keyPath = path.join(runtime, "server.key");
let master;
if (process.env.BANKVAULT_MASTER_KEY) {
  if (process.env.BANKVAULT_MASTER_KEY.length < 32)
    throw new Error(
      "BANKVAULT_MASTER_KEY должен содержать не менее 32 случайных символов.",
    );
  master = /^[a-f0-9]{64}$/i.test(process.env.BANKVAULT_MASTER_KEY)
    ? Buffer.from(process.env.BANKVAULT_MASTER_KEY, "hex")
    : createHash("sha256").update(process.env.BANKVAULT_MASTER_KEY).digest();
} else {
  if (process.env.RENDER || disk)
    throw new Error("Задайте постоянный BANKVAULT_MASTER_KEY для размещения.");
  try {
    master = await fs.readFile(keyPath);
  } catch (error) {
    if (error.code !== "ENOENT") throw error;
    if (
      (await fs.readdir(durable)).some((name) => name !== "store") ||
      (await fs.readdir(root)).length
    )
      throw new Error("Для существующих файлов нужен прежний ключ сервера.");
    master = randomBytes(32);
  }
}
if (master.length !== 32) throw new Error("Некорректный ключ сервера.");
const marker = path.join(durable, ".key-check");
const check = createHash("sha256")
  .update("seif-file-storage-v1")
  .update(master)
  .digest();
try {
  await fs.writeFile(marker, check, { mode: 0o600, flag: "wx" });
} catch (error) {
  if (error.code !== "EEXIST") throw error;
  if (!check.equals(await fs.readFile(marker)))
    throw new Error("Ключ не соответствует файлам хранилища.");
}
await fs.writeFile(keyPath, master, { mode: 0o600 });
await fs.chmod(keyPath, 0o600);
delete process.env.BANKVAULT_MASTER_KEY;
master.fill(0);
const binary =
  process.env.BANKVAULT_SERVER ||
  path.join(directory, "../build-web/bankvault_server");
const child = spawn(binary, [root, keyPath, socketPath], {
  stdio: ["ignore", "ignore", "pipe"],
  env: { PATH: process.env.PATH, LANG: "C.UTF-8" },
});
let childFailed = false,
  shuttingDown = false;
child.stderr.on("data", () => {
  console.error("Сервер вкладов сообщил об ошибке запуска.");
});
child.on("error", () => {
  childFailed = true;
});
child.on("exit", () => {
  childFailed = true;
  if (!shuttingDown) process.exit(1);
});
for (let attempt = 0; attempt < 100; attempt++) {
  if (childFailed) throw new Error("Не удалось запустить сервер вкладов.");
  try {
    await request(socketPath, "HAS_ADMIN");
    break;
  } catch (error) {
    if (attempt === 99) throw error;
    await new Promise((resolve) => setTimeout(resolve, 50));
  }
}
if (process.env.BANKVAULT_ADMIN_LOGIN && process.env.BANKVAULT_ADMIN_PASSWORD) {
  if ((await request(socketPath, "HAS_ADMIN"))[0] === "0") {
    await request(socketPath, "SETUP_ADMIN", {
      login: process.env.BANKVAULT_ADMIN_LOGIN,
      password: process.env.BANKVAULT_ADMIN_PASSWORD,
      admin: true,
    });
  }
}
delete process.env.BANKVAULT_ADMIN_PASSWORD;
const sessions = new Map(),
  challenges = new Map(),
  limits = new Map();
const idle = 5 * 60 * 1000;
let queue = Promise.resolve(),
  healthy = true;
function serial(operation) {
  const next = queue.then(operation);
  queue = next.catch(() => {});
  return next;
}
async function execute(command, identity, argument = "") {
  if (!healthy || childFailed) throw new Error("Сервис временно недоступен.");
  return request(socketPath, command, identity, argument);
}
function cookie(req) {
  return (
    req.headers.cookie
      ?.split(";")
      .map((x) => x.trim())
      .find((x) => x.startsWith("seif_session="))
      ?.slice(13) || ""
  );
}
function current(req) {
  const id = cookie(req),
    session = sessions.get(id);
  if (!session) return null;
  if (Date.now() - session.last > idle) {
    sessions.delete(id);
    return null;
  }
  session.last = Date.now();
  return session;
}
function same(a, b) {
  const left = Buffer.from(a),
    right = Buffer.from(b);
  return left.length === right.length && timingSafeEqual(left, right);
}
function respond(res, status, data) {
  res.writeHead(status, { "Content-Type": "application/json; charset=utf-8" });
  res.end(JSON.stringify(data));
}
async function body(req) {
  let parts = [],
    size = 0;
  for await (const part of req) {
    size += part.length;
    if (size > 16384) throw new Error("Запрос слишком большой.");
    parts.push(part);
  }
  try {
    const value = JSON.parse(Buffer.concat(parts).toString());
    if (!value || Array.isArray(value) || typeof value !== "object") throw 0;
    return value;
  } catch {
    throw new Error("Некорректный запрос.");
  }
}
function challenge() {
  const id = randomBytes(24).toString("hex"),
    a = randomInt(2, 10),
    b = randomInt(2, 10);
  challenges.set(id, {
    answer: String(a + b),
    expires: Date.now() + 15 * 60 * 1000,
  });
  return { id, question: `Сколько будет ${a} + ${b}?` };
}
function checkChallenge(data) {
  const saved = challenges.get(data.challengeId);
  challenges.delete(data.challengeId);
  if (!saved || saved.expires < Date.now())
    throw new Error(
      "Проверочный вопрос устарел. Введите ответ на новый вопрос. Логин и пароль сохранены.",
    );
  if (typeof data.answer !== "string" || data.answer !== saved.answer)
    throw new Error(
      "Неверный ответ. Введите ответ на новый проверочный вопрос.",
    );
}
function credentials(data) {
  if (
    typeof data.login !== "string" ||
    typeof data.password !== "string" ||
    data.login.length > 100 ||
    data.password.length > 100
  )
    throw new Error("Введите логин и пароль.");
  return {
    login: data.login,
    password: data.password,
    admin: data.admin === true,
  };
}
function limit(req, auth) {
  const ip = clientIp(req),
    key = ip + (auth ? ":auth" : ":all");
  let value = limits.get(key);
  if (!value || value.until < Date.now()) {
    value = { until: Date.now() + 60000, count: 0 };
    limits.set(key, value);
  }
  return ++value.count <= (auth ? 15 : 150);
}
const staticFiles = new Map([
  ["/", ["index.html", "text/html; charset=utf-8"]],
  ["/app.js", ["app.js", "text/javascript; charset=utf-8"]],
  ["/style.css", ["style.css", "text/css; charset=utf-8"]],
  ["/download.svg", ["download.svg", "image/svg+xml"]],
  [
    "/downloads/Seif-Vkladov-Android.apk",
    ["downloads/Seif-Vkladov-Android.apk", "application/vnd.android.package-archive"],
  ],
  ["/icon.svg", ["icon.svg", "image/svg+xml"]],
  [
    "/manifest.webmanifest",
    ["manifest.webmanifest", "application/manifest+json"],
  ],
]);
const server = http.createServer(async (req, res) => {
  res.setHeader("Cache-Control", "no-store");
  res.setHeader("X-Content-Type-Options", "nosniff");
  res.setHeader("Referrer-Policy", "no-referrer");
  res.setHeader("X-Frame-Options", "DENY");
  res.setHeader(
    "Content-Security-Policy",
    "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' data:; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'",
  );
  res.setHeader(
    "Permissions-Policy",
    "camera=(), microphone=(), geolocation=()",
  );
  if (process.env.RENDER)
    res.setHeader("Strict-Transport-Security", "max-age=31536000");
  try {
    const url = new URL(req.url, "http://localhost"),
      route = url.pathname;
    if (route === "/healthz") {
      res.writeHead(healthy && !childFailed ? 200 : 503);
      res.end(healthy && !childFailed ? "ok" : "unavailable");
      return;
    }
    if (!limit(req, false))
      return respond(res, 429, {
        error: "Слишком много запросов. Подождите минуту.",
      });
    if (req.method === "GET" && staticFiles.has(route)) {
      const [name, type] = staticFiles.get(route);
      res.setHeader("Content-Type", type);
      if (name.endsWith(".apk")) {
        res.setHeader("Content-Disposition", `attachment; filename="${path.basename(name)}"`);
      }
      res.end(await fs.readFile(path.join(directory, "public", name)));
      return;
    }
    if (route === "/api/challenge" && req.method === "GET") {
      if (challenges.size > 1000)
        return respond(res, 429, { error: "Повторите позже." });
      return respond(res, 200, challenge());
    }
    if (route === "/api/products" && req.method === "GET")
      return await serial(async () => {
        const rows = await execute("PRODUCT_TERMS", {});
        const terms = Object.fromEntries(
          rows.map((row) => {
            const [product, ...months] = row.split("\t");
            return [product, months.map(Number)];
          }),
        );
        respond(res, 200, { products: Object.keys(terms), terms });
      });
    if (route === "/api/me" && req.method === "GET") {
      const session = current(req);
      return respond(res, 200, {
        user: session ? { login: session.login, admin: session.admin } : null,
      });
    }
    if (route === "/api/deposits" && req.method === "GET")
      return await serial(async () => {
        const session = current(req);
        if (!session)
          return respond(res, 401, { error: "Войдите в приложение." });
        respond(res, 200, {
          deposits: (
            await execute(session.admin ? "ALL" : "LIST", session)
          ).map(decodeDeposit),
        });
      });
    if (req.method !== "POST")
      return respond(res, 404, { error: "Страница не найдена." });
    const expectedOrigin =
      process.env.PUBLIC_URL ||
      (process.env.RENDER_EXTERNAL_HOSTNAME
        ? `https://${process.env.RENDER_EXTERNAL_HOSTNAME}`
        : `http://${req.headers.host}`);
    if (
      req.headers.origin !== expectedOrigin ||
      req.headers["x-safe-request"] !== "1" ||
      !String(req.headers["content-type"]).startsWith("application/json")
    )
      return respond(res, 403, { error: "Запрос отклонён." });
    const data = await body(req);
    await serial(async () => {
      if (["/api/login", "/api/register", "/api/restore"].includes(route)) {
        if (!limit(req, true))
          return respond(res, 429, {
            error: "Слишком много попыток. Подождите минуту.",
          });
        checkChallenge(data);
        const identity = credentials(data);
        if (route === "/api/register") {
          identity.admin = false;
          await execute("REGISTER", identity);
          return respond(res, 200, {
            message:
              "Регистрация завершена. Теперь войдите с указанными данными.",
          });
        }
        if (route === "/api/restore") {
          if (
            typeof data.recovery !== "string" ||
            !/^([0-9a-f]{2}){32}$/i.test(data.recovery)
          )
            throw new Error("Укажите корректный ключ восстановления.");
          await execute(
            identity.admin ? "RESTORE_ADMIN" : "RESTORE",
            identity,
            Buffer.from(data.recovery, "hex"),
          );
          return respond(res, 200, {
            message: "Пароль изменён. Войдите с новым паролем.",
          });
        }
        if (
          data.otp !== undefined &&
          data.otp !== "" &&
          (typeof data.otp !== "string" || !/^\d{6}$/.test(data.otp))
        )
          throw new Error("Код подтверждения должен содержать шесть цифр.");
        const [token] = await execute(
          identity.admin ? "ADMIN_LOGIN" : "LOGIN",
          identity,
          typeof data.otp === "string" ? data.otp : "",
        );
        if (sessions.size >= 1000)
          throw new Error(
            "Достигнут предел активных сеансов. Повторите позже.",
          );
        const id = randomBytes(32).toString("hex");
        sessions.set(id, { ...identity, token, last: Date.now() });
        res.setHeader(
          "Set-Cookie",
          `seif_session=${id}; Path=/; HttpOnly; SameSite=Strict${process.env.RENDER || process.env.PUBLIC_URL?.startsWith("https:") ? "; Secure" : ""}`,
        );
        return respond(res, 200, {
          user: { login: identity.login, admin: identity.admin },
        });
      }
      const session = current(req);
      if (!session)
        return respond(res, 401, {
          error: "Сеанс завершён. Войдите повторно.",
        });
      if (route === "/api/logout") {
        try {
          await execute("LOGOUT", session);
        } finally {
          sessions.delete(cookie(req));
          res.setHeader(
            "Set-Cookie",
            "seif_session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0",
          );
        }
        return respond(res, 200, { ok: true });
      }
      if (route === "/api/deposits/save") {
        if (session.admin)
          throw new Error("Изменять вклад может его владелец.");
        if (data.edit !== undefined && typeof data.edit !== "boolean")
          throw new Error("Не удалось определить операцию с вкладом.");
        const edit = data.edit === true;
        const [account] = await execute(
          edit ? "UPDATE" : "CREATE",
          session,
          encodeDeposit(data.deposit || {}, edit),
        );
        return respond(res, 200, { message: "Вклад сохранён.", account });
      }
      if (route === "/api/deposits/delete") {
        if (session.admin) throw new Error("Удалять вклад может его владелец.");
        if (typeof data.account !== "string" || !/^\d{20}$/.test(data.account))
          throw new Error("Неверный номер вклада.");
        await execute("DELETE", session, data.account);
        return respond(res, 200, { message: "Вклад удалён." });
      }
      if (route === "/api/recovery") {
        if (
          typeof data.password !== "string" ||
          !same(session.password, data.password)
        )
          throw new Error("Текущий пароль неверный.");
        return respond(res, 200, {
          recovery: (
            await execute(
              session.admin ? "CREATE_ADMIN_RECOVERY" : "CREATE_RECOVERY",
              session,
            )
          )[0],
        });
      }
      if (route === "/api/password") {
        if (
          typeof data.current !== "string" ||
          !same(session.password, data.current)
        )
          throw new Error("Текущий пароль неверный.");
        if (typeof data.password !== "string" || data.password.length > 100)
          throw new Error("Введите новый пароль.");
        await execute(
          session.admin ? "CHANGE_ADMIN" : "CHANGE",
          session,
          data.password,
        );
        sessions.delete(cookie(req));
        return respond(res, 200, {
          message: "Пароль изменён. Войдите повторно.",
        });
      }
      if (route === "/api/verify") {
        await execute(session.admin ? "VERIFY_ADMIN" : "VERIFY", session);
        return respond(res, 200, {
          message: "Целостность хранилища подтверждена.",
        });
      }
      if (route === "/api/history") {
        if (typeof data.account !== "string" || !/^\d{20}$/.test(data.account))
          throw new Error("Неверный номер вклада.");
        return respond(res, 200, {
          history: await execute("HISTORY", session, data.account),
        });
      }
      return respond(res, 404, { error: "Операция не найдена." });
    });
  } catch (error) {
    const expired = String(error.message).startsWith("SESSION_EXPIRED:");
    if (expired) sessions.delete(cookie(req));
    respond(res, expired ? 401 : healthy ? 400 : 503, {
      error: String(error.message).replace(/^SESSION_EXPIRED:\s*/, ""),
    });
  }
});
server.requestTimeout = 15000;
server.headersTimeout = 10000;
setInterval(() => {
  const now = Date.now();
  for (const [id, s] of sessions) if (now - s.last > idle) sessions.delete(id);
  for (const [id, c] of challenges) if (c.expires < now) challenges.delete(id);
  for (const [id, l] of limits) if (l.until < now) limits.delete(id);
}, 60000).unref();
function shutdown() {
  if (shuttingDown) return;
  shuttingDown = true;
  healthy = false;
  server.close();
  queue.finally(async () => {
    if (!childFailed) {
      const stopped = once(child, "exit");
      child.kill("SIGTERM");
      await stopped;
    }
    process.exit();
  });
  setTimeout(() => process.exit(1), 5000).unref();
}
process.on("SIGTERM", shutdown);
process.on("SIGINT", shutdown);
server.listen(
  Number(process.env.PORT || 8787),
  process.env.BANKVAULT_BIND || "127.0.0.1",
  () => console.log("Сейф вкладов: веб-сервер запущен."),
);
