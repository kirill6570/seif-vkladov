import test from "node:test";
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { JSDOM } from "jsdom";
const html = await readFile(
  new URL("../public/index.html", import.meta.url),
  "utf8",
);
const script = await readFile(
  new URL("../public/app.js", import.meta.url),
  "utf8",
);
const tick = () => new Promise((resolve) => setTimeout(resolve, 20));
test("Кнопки веб-интерфейса: форма, ошибки, отмена, фильтр, история, отчёт и выход", async () => {
  const dom = new JSDOM(html, {
    url: "http://localhost/",
    runScripts: "outside-only",
  });
  const w = dom.window,
    doc = w.document,
    calls = [];
  const row = {
    account: "40817810000000000001",
    owner: "Иванов Иван Иванович",
    product: "Долгосрочный",
    opened: "2026-12-12",
    kopecks: 100000,
    rateBasisPoints: 1000,
    months: 12,
  };
  let rows = [row],
    deleteError = true,
    printed = false,
    saveError = true;
  w.HTMLDialogElement.prototype.showModal = function () {
    this.open = true;
  };
  w.HTMLDialogElement.prototype.close = function () {
    this.open = false;
  };
  w.print = () => {
    printed = true;
  };
  w.fetch = async (url, options = {}) => {
    const route = url.replace("/api/", "");
    calls.push(route);
    let result = {},
      ok = true;
    if (route === "me") result = { user: { login: row.owner, admin: false } };
    if (route === "products")
      result = {
        products: [
          "Долгосрочный",
          "Стабильный доход",
          "Детская копилка",
          "Срочный",
        ],
        terms: {
          Долгосрочный: [12, 18, 24, 36],
          "Стабильный доход": [6, 12, 18, 24],
          "Детская копилка": [0],
          Срочный: [3, 4, 5],
        },
      };
    if (route === "deposits") result = { deposits: rows };
    if (route === "challenge") result = { id: "fixture", question: "Проверка" };
    if (route === "history") result = { history: ["Создание вклада"] };
    if (route === "verify") result = { message: "Проверка пройдена" };
    if (route === "deposits/save") {
      if (saveError) {
        result = { error: "Введите фамилию, имя и отчество без цифр." };
        ok = false;
      } else {
        rows = [{ ...JSON.parse(options.body).deposit }];
        result = { message: "Вклад сохранён" };
      }
    }
    if (route === "deposits/delete") {
      if (deleteError) {
        result = { error: "Попробуйте ещё раз" };
        ok = false;
      } else {
        rows = [];
        result = { message: "Вклад удалён" };
      }
    }
    return { ok, status: ok ? 200 : 400, json: async () => result };
  };
  const click = async (id) => {
    assert.ok(doc.getElementById(id), id);
    doc.getElementById(id).click();
    await tick();
  };
  const button = async (text) => {
    const b = [...doc.querySelectorAll("#deposits button")].find(
      (x) => x.textContent === text,
    );
    assert.ok(b, text);
    b.click();
    await tick();
  };
  const submit = async (form) => {
    form.dispatchEvent(
      new w.Event("submit", { bubbles: true, cancelable: true }),
    );
    await tick();
  };
  try {
    w.eval(script);
    await tick();
    assert.equal(doc.getElementById("dashboard").hidden, false);
    assert.equal(doc.querySelectorAll("#deposits article").length, 1);
    await click("add");
    let form = doc.getElementById("deposit-form");
    assert.equal(form.elements.account, undefined);
    assert.equal(form.elements.product.tagName, "SELECT");
    assert.equal(form.elements.product.options.length, 5);
    const choose = (product) => {
      form.elements.product.value = product;
      form.elements.product.dispatchEvent(new w.Event("change"));
    };
    assert.ok(form.elements.months.disabled);
    choose("Срочный");
    assert.deepEqual(
      [...form.elements.months.options].slice(1).map((o) => o.text),
      ["3 месяца", "4 месяца", "5 месяцев"],
    );
    form.elements.months.value = "5";
    choose("Детская копилка");
    assert.ok(form.elements.months.disabled);
    assert.equal(form.elements.months.value, "0");
    assert.equal(form.elements.months.selectedOptions[0].text, "Бессрочно");
    choose(row.product);
    assert.equal(form.elements.months.value, "");
    assert.equal(form.elements.months.options[3].text, "2 года");
    for (const [key, value] of Object.entries({
      owner: "123",
      product: row.product,
      months: "12",
      amount: "1000",
      rate: "10",
    }))
      form.elements[key].value = value;
    await submit(form);
    assert.match(form.querySelector(".error").textContent, /без цифр/);
    assert.equal(form.elements.owner.value, "123");
    assert.equal(doc.getElementById("dialog").open, true);
    await click("cancel-deposit");
    assert.equal(doc.getElementById("discard-dialog").open, true);
    await click("discard-no");
    assert.equal(form.elements.owner.value, "123");
    await click("close-dialog");
    await click("discard-yes");
    assert.equal(doc.getElementById("dialog").open, false);
    await button("Изменить");
    form = doc.getElementById("deposit-form");
    assert.equal(form.elements.account.readOnly, true);
    choose("Стабильный доход");
    form.elements.months.value = "12";
    saveError = false;
    await submit(form);
    assert.equal(rows[0].product, "Стабильный доход");
    await click("filters");
    form = doc.getElementById("filter-form");
    form.elements.minimum.value = "-10";
    await submit(form);
    assert.ok(form.querySelector(".error"));
    form.elements.minimum.value = "99999999999999999999";
    await submit(form);
    assert.equal(doc.getElementById("dialog").open, true);
    form.elements.minimum.value = "100000";
    await submit(form);
    assert.equal(doc.querySelectorAll("#deposits article").length, 0);
    await click("filters");
    await click("clear-filter");
    assert.equal(doc.querySelectorAll("#deposits article").length, 1);
    await button("Подробнее");
    await click("history");
    assert.match(doc.getElementById("history-result").textContent, /Создание/);
    await click("close-dialog");
    await click("report");
    form = doc.getElementById("report-form");
    form.elements.from.value = "30.02.2026";
    await submit(form);
    assert.match(form.querySelector(".error").textContent, /дату/);
    form.elements.from.value = "01.12.2026";
    form.elements.to.value = "31.12.2026";
    await submit(form);
    assert.ok(doc.getElementById("print-report"));
    await click("print");
    assert.equal(printed, true);
    await click("close-dialog");
    await click("settings");
    await click("verify");
    assert.ok(calls.includes("verify"));
    await click("close-dialog");
    await button("Удалить");
    await click("delete-no");
    assert.equal(rows.length, 1);
    await button("Удалить");
    await click("delete-yes");
    assert.equal(rows.length, 1);
    assert.match(
      doc.querySelector("#dialog-body .error").textContent,
      /ещё раз/,
    );
    assert.equal(doc.getElementById("delete-yes").disabled, false);
    deleteError = false;
    await click("delete-yes");
    assert.equal(rows.length, 0);
    assert.equal(doc.querySelectorAll("#deposits article").length, 0);
    await click("logout");
    assert.equal(doc.getElementById("dashboard").hidden, true);
    assert.ok(calls.includes("logout"));
    await click("admin");
    assert.equal(doc.getElementById("register").hidden, true);
    assert.match(
      doc.getElementById("auth-title").textContent,
      /администратора/,
    );
    await click("admin");
    await click("register");
    assert.equal(doc.getElementById("confirm-row").hidden, false);
    await click("back-login");
    await click("forgot");
    assert.equal(doc.getElementById("recovery-row").hidden, false);
  } finally {
    w.close();
  }
});
