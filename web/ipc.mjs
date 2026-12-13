import net from "node:net";
import { randomBytes } from "node:crypto";
export function request(socketPath, command, identity = {}, argument = "") {
  return new Promise((resolve, reject) => {
    const socket = net.createConnection(socketPath);
    let buffer = Buffer.alloc(0),
      fields = [],
      expected = null,
      done = false;
    function finish(error, value) {
      if (done) return;
      done = true;
      socket.destroy();
      error ? reject(error) : resolve(value);
    }
    socket.setTimeout(30000, () =>
      finish(new Error("Сервер не ответил вовремя.")),
    );
    socket.on("error", () => finish(new Error("Сервер вкладов недоступен.")));
    socket.on("end", () => {
      if (!done) finish(new Error("Неполный ответ сервера."));
    });
    socket.on("connect", () => {
      const values = [
        "BANKVAULT-2",
        command,
        identity.login || "",
        identity.password || "",
        identity.admin ? "1" : "0",
        identity.token || "",
        randomBytes(16).toString("hex"),
        argument,
      ];
      socket.write(
        Buffer.concat(
          values.map((value) => {
            const data = Buffer.from(value);
            const size = Buffer.alloc(4);
            size.writeUInt32BE(data.length);
            return Buffer.concat([size, data]);
          }),
        ),
      );
    });
    socket.on("data", (chunk) => {
      buffer = Buffer.concat([buffer, chunk]);
      if (buffer.length > 16 * 1024 * 1024)
        return finish(new Error("Ответ сервера слишком большой."));
      while (buffer.length >= 4) {
        const size = buffer.readUInt32BE();
        if (size > 8 * 1024 * 1024)
          return finish(new Error("Некорректный ответ сервера."));
        if (buffer.length < size + 4) break;
        fields.push(
          buffer
            .subarray(4, 4 + size)
            .toString(
              (command === "CREATE_RECOVERY" ||
                command === "CREATE_ADMIN_RECOVERY") &&
                fields.length >= 2
                ? "hex"
                : "utf8",
            ),
        );
        buffer = buffer.subarray(4 + size);
        if (fields.length === 2) {
          if (fields[0] === "ERROR") return finish(new Error(fields[1]));
          if (
            fields[0] !== "OK" ||
            !/^\d+$/.test(fields[1]) ||
            +fields[1] > 100000
          )
            return finish(new Error("Некорректный ответ сервера."));
          expected = +fields[1] + 2;
        }
        if (fields.length === expected) return finish(null, fields.slice(2));
      }
    });
  });
}
export function decodeDeposit(row) {
  const [account, owner, product, opened, kopecks, rateBasisPoints, months] =
    row.trimEnd().split("\n");
  return {
    account,
    owner,
    product,
    opened,
    kopecks: Number(kopecks),
    rateBasisPoints: Number(rateBasisPoints),
    months: Number(months),
  };
}
export function encodeDeposit(d, edit) {
  if (edit && (typeof d.account !== "string" || !/^\d{20}$/.test(d.account)))
    throw new Error("Неверный номер вклада.");
  if (!edit && d.account !== undefined)
    throw new Error("Номер присваивается автоматически. Обновите страницу.");
  for (const field of ["owner", "product", "opened"])
    if (typeof d[field] !== "string" || /[\r\n\t\0]/.test(d[field]))
      throw new Error("Проверьте поля вклада.");
  for (const field of ["kopecks", "rateBasisPoints", "months"])
    if (!Number.isSafeInteger(d[field]) || d[field] < 0)
      throw new Error("Сумма, ставка и срок должны быть корректными числами.");
  return [
    ...(edit ? [d.account] : []),
    d.owner,
    d.product,
    d.opened,
    d.kopecks,
    d.rateBasisPoints,
    d.months,
    "",
  ].join("\n");
}
