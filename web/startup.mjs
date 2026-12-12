import http from "node:http";
// Во время смены экземпляра HTTP доступен, но операции с данными запрещены.
// Это позволяет хостингу завершить старый процесс и передать блокировку новому.
export async function waitForPreviousInstance(port, host) {
  const server = http.createServer((req, res) => {
    const health = req.method === "GET" && req.url === "/healthz";
    res.writeHead(health ? 200 : 503, {
      "Content-Type": "application/json; charset=utf-8",
      "Cache-Control": "no-store",
      "Retry-After": "2",
      "X-Content-Type-Options": "nosniff",
    });
    res.end(JSON.stringify(health
      ? { status: "updating" }
      : { error: "Приложение обновляется. Повторите действие через несколько секунд." }));
  });
  await new Promise((resolve, reject) => {
    server.once("error", reject);
    server.listen(port, host, resolve);
  });
  console.log("Ожидание завершения предыдущей версии приложения.");
  return () => new Promise(resolve => {
    server.close(resolve);
    server.closeIdleConnections();
  });
}
