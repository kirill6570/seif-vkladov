import test from "node:test";
import assert from "node:assert/strict";
import { clientIp } from "../client-ip.mjs";

test("Локальный прокси разделяет клиентов, прямой запрос не меняет адрес", () => {
  const env = { BANKVAULT_LOCAL_PROXY: "1" };
  const req = {
    socket: { remoteAddress: "127.0.0.1" },
    headers: { "x-real-ip": "192.0.2.10", "x-forwarded-for": "192.0.2.99" },
  };
  assert.equal(clientIp(req, env), "192.0.2.10");
  req.headers["x-real-ip"] = "2001:db8::2";
  assert.equal(clientIp(req, env), "2001:db8::2");
  assert.equal(clientIp(req, {}), "127.0.0.1");
  req.socket.remoteAddress = "192.0.2.20";
  assert.equal(clientIp(req, env), "192.0.2.20");
  req.headers["x-forwarded-for"] = "192.0.2.10, 192.0.2.33";
  assert.equal(clientIp(req, { RENDER: "true" }), "192.0.2.33");
});
