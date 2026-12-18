import { isIP } from "node:net";

export function clientIp(req, env = process.env) {
  const remote = req.socket.remoteAddress;
  if (env.RENDER) {
    const forwarded = String(req.headers["x-forwarded-for"] || "")
      .split(",").at(-1).trim();
    if (isIP(forwarded)) return forwarded;
  }
  if (env.BANKVAULT_LOCAL_PROXY === "1" && remote === "127.0.0.1") {
    const address = req.headers["x-real-ip"];
    if (typeof address === "string" && isIP(address)) return address;
  }
  return remote;
}
