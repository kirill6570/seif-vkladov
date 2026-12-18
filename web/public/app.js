"use strict";
const $ = (id) => document.getElementById(id);
const money = (value) =>
  new Intl.NumberFormat("ru-RU", {
    style: "currency",
    currency: "RUB",
    maximumFractionDigits: 2,
  }).format(value / 100);
const date = (value) => value.split("-").reverse().join(".");
const escape = (value) =>
  String(value).replace(
    /[&<>"']/g,
    (c) =>
      ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[
        c
      ],
  );
let user = null,
  deposits = [],
  mode = "login",
  administrator = false,
  challengeId = "",
  filters = { minimum: "", sort: "newest" },
  toastTimer;
async function api(route, data) {
  const response = await fetch("/api/" + route, {
    method: data === undefined ? "GET" : "POST",
    headers:
      data === undefined
        ? {}
        : { "Content-Type": "application/json", "X-Safe-Request": "1" },
    body: data === undefined ? undefined : JSON.stringify(data),
  });
  const result = await response.json();
  if (!response.ok) {
    if (response.status === 401) {
      user = null;
      showUser();
    }
    throw new Error(result.error || "Не удалось выполнить операцию.");
  }
  return result;
}
function toast(message) {
  $("toast").textContent = message;
  $("toast").hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => ($("toast").hidden = true), 6000);
}
async function newChallenge() {
  try {
    const value = await api("challenge");
    challengeId = value.id;
    $("challenge-question").textContent = value.question;
    $("auth-form").elements.answer.value = "";
  } catch (e) {
    $("challenge-question").textContent =
      "Проверка недоступна. Обновите страницу.";
  }
}
function setMode(value) {
  mode = value;
  $("auth-error").hidden = true;
  $("auth-form").reset();
  $("auth-form").elements.password.type = "password";
  $("show-password").textContent = "Показать";
  $("show-password").setAttribute("aria-label", "Показать пароль");
  $("confirm-row").hidden = mode !== "register";
  $("recovery-row").hidden = mode !== "restore";
  $("password-hint").hidden = mode === "login";
  $("otp-row").hidden = true;
  $("forgot").hidden = mode !== "login";
  $("register").hidden = mode !== "login" || administrator;
  $("back-login").hidden = mode === "login";
  $("admin").hidden = mode !== "login";
  $("admin").textContent = administrator
    ? "Войти как пользователь"
    : "Войти как администратор";
  $("auth-title").textContent =
    mode === "register"
      ? "Регистрация"
      : mode === "restore"
        ? "Восстановление доступа"
        : administrator
          ? "Вход администратора"
          : "Вход в приложение";
  $("password-label").textContent =
    mode === "restore"
      ? "Новый пароль"
      : administrator
        ? "Пароль администратора"
        : "Пароль";
  $("auth-submit").textContent =
    mode === "register"
      ? "Зарегистрироваться"
      : mode === "restore"
        ? "Восстановить доступ"
        : "Войти";
  $("auth-description").textContent =
    mode === "register"
      ? "Укажите фамилию, имя и отчество без цифр, с одним пробелом между словами."
      : mode === "restore"
        ? "Нужен файл с ключом, который вы сохранили заранее."
        : administrator
          ? "Используйте отдельные логин и личный пароль администратора. Учётная запись пользователя здесь не подойдёт."
          : "Введите данные своей учётной записи.";
  $("auth-form").elements.password.autocomplete =
    mode === "login" ? "current-password" : "new-password";
  newChallenge();
}
$("register").onclick = () => {
  administrator = false;
  setMode("register");
};
$("forgot").onclick = () => setMode("restore");
$("back-login").onclick = () => setMode("login");
$("admin").onclick = () => {
  administrator = !administrator;
  setMode("login");
};
$("show-password").onclick = () => {
  const field = $("auth-form").elements.password;
  field.type = field.type === "password" ? "text" : "password";
  $("show-password").textContent =
    field.type === "text" ? "Скрыть" : "Показать";
  $("show-password").setAttribute(
    "aria-label",
    field.type === "text" ? "Скрыть пароль" : "Показать пароль",
  );
};
$("auth-form").onsubmit = async (event) => {
  event.preventDefault();
  const form = event.currentTarget,
    button = $("auth-submit");
  $("auth-error").hidden = true;
  try {
    const fields = form.elements,
      login = fields.login.value,
      password = fields.password.value;
    if (!login || !password) throw new Error("Введите логин и пароль.");
    if (
      mode !== "login" &&
      fields.confirm.value !== password &&
      mode === "register"
    )
      throw new Error("Пароли не совпадают.");
    const data = {
      login,
      password,
      admin: administrator,
      otp: fields.otp.value,
      challengeId,
      answer: fields.answer.value,
    };
    if (mode === "restore") {
      const file = fields.recovery.files[0];
      if (!file || file.size > 4096)
        throw new Error("Выберите файл с ключом восстановления.");
      data.recovery = (await file.text()).trim();
    }
    button.disabled = true;
    const result = await api(
      mode === "register"
        ? "register"
        : mode === "restore"
          ? "restore"
          : "login",
      data,
    );
    if (result.user) {
      user = result.user;
      form.reset();
      showUser();
      await loadDeposits();
    } else {
      toast(result.message);
      setMode("login");
    }
  } catch (error) {
    const needsCode =
      mode === "login" && error.message.startsWith("MFA_REQUIRED:");
    if (needsCode) $("otp-row").hidden = false;
    $("auth-error").textContent = needsCode
      ? "Для входа нужен код подтверждения. Введите шесть цифр из приложения на телефоне."
      : error.message;
    $("auth-error").hidden = false;
    await newChallenge();
  } finally {
    button.disabled = false;
  }
};
function showUser() {
  const signed = !!user;
  $("welcome").hidden = signed;
  $("dashboard").hidden = !signed;
  $("identity").hidden = !signed;
  if (signed) {
    $("user-name").textContent = user.login;
    $("dashboard-title").textContent = user.admin
      ? "Все вклады и счета"
      : "Мои вклады и счета";
    $("dashboard-role").textContent = user.admin
      ? "Администрирование"
      : "Личный кабинет";
    $("add").hidden = user.admin;
  } else {
    deposits = [];
    filters = { minimum: "", sort: "newest" };
    $("search").value = "";
    $("dialog-body").replaceChildren();
    $("discard-dialog").close();
    $("deposits").replaceChildren();
    $("user-name").textContent = "";
    $("dialog").close();
    setMode("login");
  }
}
$("logout").onclick = async () => {
  try {
    await api("logout", {});
  } catch (error) {
    toast(error.message);
  }
  user = null;
  showUser();
};
async function loadDeposits() {
  $("loading").hidden = false;
  try {
    const owner = user;
    const result = await api("deposits");
    if (user !== owner) return;
    deposits = result.deposits;
    renderDeposits();
  } catch (error) {
    toast(error.message);
  } finally {
    $("loading").hidden = true;
  }
}
function termLabel(months) {
  if (months === 0) return "Бессрочно";
  if (months === 18) return "1 год 6 месяцев";
  const years = months % 12 === 0;
  const n = years ? months / 12 : months;
  const forms = years
    ? { one: "год", few: "года", many: "лет" }
    : { one: "месяц", few: "месяца", many: "месяцев" };
  return n + " " + forms[new Intl.PluralRules("ru").select(n)];
}
function interest(d) {
  const numerator =
    BigInt(d.kopecks) * BigInt(d.rateBasisPoints) * BigInt(d.months || 1);
  return Number((numerator + 60000n) / 120000n);
}
function incomeTitle(d) {
  return d.months ? "Доход за срок" : "Оценка за месяц";
}
function selected() {
  const query = $("search").value.toLocaleLowerCase("ru");
  let rows = deposits.filter(
    (d) =>
      (d.owner + " " + d.product).toLocaleLowerCase("ru").includes(query) &&
      d.kopecks >= Math.round(Number(filters.minimum || 0) * 100),
  );
  rows.sort(
    filters.sort === "amount"
      ? (a, b) => b.kopecks - a.kopecks
      : filters.sort === "rate"
        ? (a, b) => b.rateBasisPoints - a.rateBasisPoints
        : (a, b) => b.opened.localeCompare(a.opened),
  );
  return rows;
}
function renderDeposits() {
  $("total").textContent = money(
    deposits.reduce((sum, d) => sum + d.kopecks, 0),
  );
  const fixed = deposits.filter((d) => d.months > 0);
  const savings = deposits.filter((d) => d.months === 0);
  const income = (rows) => money(rows.reduce((sum, d) => sum + interest(d), 0));
  $("interest").textContent = income(fixed);
  $("savings-income").hidden = !savings.length;
  $("savings-income").textContent =
    "По бессрочным счетам за месяц ≈ " + income(savings);
  $("count").textContent = deposits.length;
  const rows = selected();
  $("filter-status").hidden = !filters.minimum;
  $("filter-status").textContent =
    `Показаны вклады от ${money(Number(filters.minimum || 0) * 100)}: ${rows.length}`;
  const container = $("deposits");
  container.replaceChildren();
  if (!rows.length) {
    container.innerHTML = `<div class="panel empty"><h2>${deposits.length ? "Ничего не найдено" : "Пока нет вкладов и счетов"}</h2><p>${deposits.length ? "Попробуйте изменить условия поиска или отбора." : user.admin ? "Здесь появятся вклады зарегистрированных пользователей." : "Выберите вклад или счёт и сохраните его условия."}</p></div>`;
    return;
  }
  for (const d of rows) {
    const card = document.createElement("article");
    card.className = "panel deposit";
    card.innerHTML = `<div class="deposit-top"><h2>${escape(d.product)}</h2><span>${escape(d.rateBasisPoints / 100)} %</span></div><div class="owner">${escape(d.owner)}</div><div class="amount">${money(d.kopecks)}</div><div class="account">Номер: ${"•".repeat(16)}${escape(d.account.slice(-4))}</div><dl><div><dt>Дата открытия</dt><dd>${date(d.opened)}</dd></div><div><dt>Срок</dt><dd>${termLabel(d.months)}</dd></div><div><dt>${incomeTitle(d)}</dt><dd>${money(interest(d))}</dd></div><div><dt>Ставка в год</dt><dd>${d.rateBasisPoints / 100} %</dd></div></dl><div class="card-actions"></div>`;
    const actions = card.querySelector(".card-actions");
    const add = (text, handler, className = "secondary") => {
      const button = document.createElement("button");
      button.textContent = text;
      button.className = className;
      button.onclick = handler;
      actions.append(button);
    };
    add("Подробнее", () => showDetails(d));
    if (!user.admin) {
      add("Изменить", () => editDeposit(d));
      add("Удалить", () => deleteDeposit(d), "quiet");
    }
    container.append(card);
  }
}
$("search").oninput = renderDeposits;
function dialog(title, html) {
  $("dialog").onbeforeclose = null;
  $("dialog-title").textContent = title;
  $("dialog-body").innerHTML = html;
  if (!$("dialog").open) $("dialog").showModal();
}
function requestCloseDialog() {
  if ($("dialog").onbeforeclose?.() === false) return;
  $("dialog").close();
}
$("close-dialog").onclick = requestCloseDialog;
$("dialog").addEventListener("cancel", (event) => {
  event.preventDefault();
  requestCloseDialog();
});
$("discard-no").onclick = () => $("discard-dialog").close();
$("discard-yes").onclick = () => {
  $("discard-dialog").close();
  $("dialog").close();
};
function formError(form, error) {
  let node = form.querySelector(".error");
  if (!node) {
    node = document.createElement("div");
    node.className = "error";
    node.setAttribute("role", "alert");
    form.append(node);
  }
  node.textContent = error.message;
  node.scrollIntoView?.({ block: "nearest" });
}
function dateMask(input) {
  input.addEventListener("input", () => {
    if (
      !/^\d{0,8}$/.test(input.value) &&
      !/^\d{2}\.\d{0,2}\d?$/.test(input.value) &&
      !/^\d{2}\.\d{2}\.\d{0,4}$/.test(input.value)
    )
      return;
    const digits = input.value.replace(/\./g, "");
    input.value =
      digits.slice(0, 2) +
      (digits.length > 2 ? "." + digits.slice(2, 4) : "") +
      (digits.length > 4 ? "." + digits.slice(4) : "");
  });
}
async function editDeposit(d) {
  let products, terms;
  try {
    ({ products, terms } = await api("products"));
  } catch (error) {
    toast(error.message);
    return;
  }
  dialog(
    d ? "Изменение условий" : "Новый вклад или счёт",
    `<p class="muted">${d ? "Номер изменить нельзя." : "При сохранении программа сама присвоит номер."}</p><form id="deposit-form" novalidate><div class="form-grid">${d ? '<label class="wide">Номер вклада<input name="account" readonly></label>' : ""}<label class="wide">Фамилия, имя, отчество вкладчика<input name="owner" maxlength="60" required></label><label class="wide">Банковский продукт<select name="product" required><option value="">Выберите продукт</option>${products.map((product) => `<option value="${escape(product)}">${escape(product)}</option>`).join("")}</select></label><label>Дата открытия — ДД.ММ.ГГГГ<input name="opened" inputmode="numeric" placeholder="ДД.ММ.ГГГГ" required></label><label>Сумма, ₽<input name="amount" inputmode="decimal" required></label><label>Ставка в год, % (0,01–40)<input name="rate" inputmode="decimal" required></label><label>Срок<select name="months" required disabled aria-describedby="term-note"></select></label><small class="wide hint" id="term-note" hidden></small></div><div class="dialog-actions"><button type="button" class="secondary" id="cancel-deposit">Отмена</button><button class="primary">Сохранить</button></div></form>`,
  );
  const form = $("deposit-form"),
    f = form.elements;
  dateMask(f.opened);
  const previousProduct = d && !products.includes(d.product);
  if (previousProduct)
    f.product.add(new Option(d.product + " (архивный)", d.product));
  function choices() {
    const name = f.product.value;
    const list = [...(Object.hasOwn(terms, name) ? terms[name] : [])];
    if (d && name === d.product && !list.includes(d.months))
      list.push(d.months);
    return list;
  }
  function updateTerms() {
    const name = f.product.value,
      list = choices();
    const perpetual = list.length === 1 && list[0] === 0;
    const original = d && name === d.product;
    f.months.replaceChildren();
    if (!perpetual)
      f.months.add(
        new Option(name ? "Выберите срок" : "Сначала выберите продукт", ""),
      );
    for (const m of list) {
      const legacy = original && !terms[name]?.includes(m);
      f.months.add(
        new Option(termLabel(m) + (legacy ? " (прежний срок)" : ""), String(m)),
      );
    }
    f.months.disabled = !name || perpetual;
    if (original) f.months.value = String(d.months);
    const hint = $("term-note");
    hint.textContent = perpetual
      ? "Счёт без даты окончания. Доход за месяц оценим при неизменных сумме и ставке."
      : original && !terms[name]?.includes(d.months)
        ? "Старый срок можно оставить для этой записи."
        : "";
    hint.hidden = !hint.textContent;
  }
  f.product.onchange = updateTerms;
  if (d) {
    for (const key of ["account", "owner", "product"]) f[key].value = d[key];
    f.opened.value = date(d.opened);
    f.amount.value = (d.kopecks / 100).toFixed(2);
    f.rate.value = (d.rateBasisPoints / 100).toFixed(2);
  } else {
    f.owner.value = user.login;
    f.opened.value = date(new Date().toLocaleDateString("sv-SE"));
  }
  updateTerms();
  const initialValues = JSON.stringify([...new FormData(form)]);
  $("dialog").onbeforeclose = () => {
    if (JSON.stringify([...new FormData(form)]) === initialValues) return true;
    $("discard-dialog").showModal();
    return false;
  };
  $("cancel-deposit").onclick = requestCloseDialog;
  form.onsubmit = async (event) => {
    event.preventDefault();
    const submit = form.querySelector("button[type=submit],button.primary");
    try {
      const decimal = (value) => {
        if (!/^\d+(?:[.,]\d{1,2})?$/.test(value))
          throw new Error(
            "Введите число без пробелов, не более двух знаков после запятой.",
          );
        return Math.round(Number(value.replace(",", ".")) * 100);
      };
      if (!/^\d{2}\.\d{2}\.\d{4}$/.test(f.opened.value))
        throw new Error("Введите дату в формате ДД.ММ.ГГГГ.");
      if (!f.product.value) throw new Error("Выберите банковский продукт.");
      if (!choices().some((m) => String(m) === f.months.value))
        throw new Error("Выберите срок из списка для этого продукта.");
      const deposit = {
        ...(d ? { account: d.account } : {}),
        owner: f.owner.value,
        product: f.product.value,
        opened: f.opened.value.split(".").reverse().join("-"),
        kopecks: decimal(f.amount.value),
        rateBasisPoints: decimal(f.rate.value),
        months: Number(f.months.value),
      };
      if (
        !Number.isSafeInteger(deposit.kopecks) ||
        deposit.kopecks < 1 ||
        deposit.kopecks > 1e12
      )
        throw new Error("Введите сумму от 0,01 до 10 млрд рублей.");
      if (deposit.rateBasisPoints < 1 || deposit.rateBasisPoints > 4000)
        throw new Error("Введите ставку от 0,01 до 40 % годовых.");

      submit.disabled = true;
      const result = await api("deposits/save", { deposit, edit: !!d });
      $("dialog").close();
      toast(result.message);
      await loadDeposits();
    } catch (error) {
      formError(form, error);
    } finally {
      submit.disabled = false;
    }
  };
}
$("add").onclick = () => editDeposit();
function deleteDeposit(d) {
  dialog(
    "Удаление вклада",
    `<p>Удалить ${d.months ? "вклад" : "счёт"} «${escape(d.product)}» с номером •••• ${escape(d.account.slice(-4))} на сумму ${money(d.kopecks)}?</p><p class="muted">Запись будет удалена из вашего хранилища.</p><div class="dialog-actions"><button class="secondary" id="delete-no">Нет, оставить</button><button class="danger" id="delete-yes">Да, удалить</button></div>`,
  );
  $("delete-no").onclick = () => $("dialog").close();
  const yes = $("delete-yes"),
    no = $("delete-no"),
    owner = user;
  yes.onclick = async () => {
    yes.disabled = no.disabled = true;
    $("dialog").onbeforeclose = () => false;
    try {
      await api("deposits/delete", { account: d.account });
      if (user !== owner) return;
      deposits = deposits.filter((item) => item.account !== d.account);
      renderDeposits();
      $("dialog").close();
      toast("Вклад удалён.");
    } catch (error) {
      if (user === owner) formError($("dialog-body"), error);
      else toast(error.message);
    } finally {
      yes.disabled = no.disabled = false;
      $("dialog").onbeforeclose = null;
    }
  };
}
function showDetails(d) {
  dialog(
    d.months ? "Сведения о вкладе" : "Сведения о счёте",
    `<h3>${escape(d.product)}</h3><p>${escape(d.owner)}</p><p>Сумма: <strong>${money(d.kopecks)}</strong><br>Ставка: ${d.rateBasisPoints / 100} % годовых<br>Срок: ${termLabel(d.months)}<br>Дата открытия: ${date(d.opened)}<br>${incomeTitle(d)}: ${money(interest(d))}</p><p class="hint">${d.months ? "Простые проценты за весь срок без капитализации." : "Оценка за 1/12 года при неизменных сумме и ставке, без капитализации."}</p><button class="secondary" id="history">История изменений</button><div id="history-result"></div>`,
  );
  $("history").onclick = async () => {
    try {
      const value = await api("history", { account: d.account });
      $("history-result").replaceChildren();
      const pre = document.createElement("pre");
      pre.className = "history";
      pre.textContent = value.history.join("\n\n") || "Изменений пока нет.";
      $("history-result").append(pre);
    } catch (error) {
      toast(error.message);
    }
  };
}
$("filters").onclick = () => {
  dialog(
    "Отбор и сортировка",
    `<form id="filter-form" novalidate><label>Минимальная сумма, ₽<input name="minimum" inputmode="decimal"></label><label>Сортировать<select name="sort"><option value="newest">По дате открытия</option><option value="amount">По сумме, сначала больше</option><option value="rate">По ставке, сначала выше</option></select></label><div class="dialog-actions"><button type="button" class="secondary" id="clear-filter">Сбросить</button><button class="primary">Применить</button></div></form>`,
  );
  const form = $("filter-form");
  form.elements.minimum.value = filters.minimum;
  form.elements.sort.value = filters.sort;
  $("clear-filter").onclick = () => {
    filters = { minimum: "", sort: "newest" };
    $("dialog").close();
    renderDeposits();
  };
  form.onsubmit = (event) => {
    event.preventDefault();
    const minimum = form.elements.minimum.value.replace(",", ".");
    if (
      minimum &&
      (!/^\d+(?:\.\d{1,2})?$/.test(minimum) ||
        !Number.isFinite(Number(minimum)) ||
        Number(minimum) > 10000000000)
    )
      return formError(
        form,
        new Error(
          "Минимальная сумма: от 0 до 10 млрд рублей, не более двух знаков после запятой.",
        ),
      );
    filters = { minimum, sort: form.elements.sort.value };
    $("dialog").close();
    renderDeposits();
  };
};
$("settings").onclick = () => {
  dialog(
    "Безопасность",
    `<p class="muted">После пяти минут бездействия потребуется повторный вход.</p><button class="secondary full" id="verify">Проверить целостность хранилища</button><h3>Ключ восстановления</h3><p class="hint">Сохраните отдельный файл. Он потребуется, если вы забудете пароль. Новый ключ заменяет прежний.</p><form id="recovery-form" novalidate><label>Текущий пароль<input name="password" type="password" autocomplete="current-password"></label><button class="secondary full spaced">Сохранить ключ в файл</button></form><h3>Изменение пароля</h3><form id="password-form" novalidate><label>Текущий пароль<input name="current" type="password" autocomplete="current-password"></label><label>Новый пароль<input name="password" type="password" autocomplete="new-password"></label><p class="hint">От 8 до 16 символов, включая буквы и цифры. Прежние пароли использовать нельзя.</p><label>Повторите новый пароль<input name="confirm" type="password" autocomplete="new-password"></label><div class="dialog-actions"><button class="primary">Изменить пароль</button></div></form>`,
  );
  $("verify").onclick = async () => {
    try {
      toast((await api("verify", {})).message);
    } catch (error) {
      toast(error.message);
    }
  };
  $("recovery-form").onsubmit = async (event) => {
    event.preventDefault();
    const form = event.currentTarget;
    try {
      const result = await api("recovery", {
        password: form.elements.password.value,
      });
      form.reset();
      const blob = new Blob([result.recovery + "\n"], {
          type: "text/plain;charset=utf-8",
        }),
        url = URL.createObjectURL(blob),
        link = document.createElement("a");
      link.href = url;
      link.download = "Ключ восстановления — Сейф вкладов.txt";
      link.click();
      setTimeout(() => URL.revokeObjectURL(url), 10000);
      toast("Ключ подготовлен. Сохраните скачанный файл отдельно.");
    } catch (error) {
      formError(form, error);
    }
  };
  $("password-form").onsubmit = async (event) => {
    event.preventDefault();
    const form = event.currentTarget;
    try {
      if (form.elements.password.value !== form.elements.confirm.value)
        throw new Error("Новые пароли не совпадают.");
      const result = await api("password", {
        current: form.elements.current.value,
        password: form.elements.password.value,
      });
      user = null;
      showUser();
      toast(result.message);
    } catch (error) {
      formError(form, error);
    }
  };
};
$("report").onclick = () => {
  dialog(
    "Отчёт по вкладам",
    `<form id="report-form" novalidate><p class="hint">Отберите вклады по дате открытия. Отчёт можно распечатать или сохранить в PDF через меню печати браузера.</p><div class="form-grid"><label>Начало периода<input name="from" placeholder="ДД.ММ.ГГГГ" inputmode="numeric" maxlength="10"></label><label>Конец периода<input name="to" placeholder="ДД.ММ.ГГГГ" inputmode="numeric" maxlength="10"></label></div><div class="dialog-actions"><button class="primary">Сформировать</button></div></form><div id="report-result"></div>`,
  );
  const form = $("report-form");
  dateMask(form.elements.from);
  dateMask(form.elements.to);
  form.onsubmit = (event) => {
    event.preventDefault();
    try {
      $("report-result").replaceChildren();
      const parse = (value) => {
        if (!value) return "";
        if (!/^\d{2}\.\d{2}\.\d{4}$/.test(value))
          throw new Error("Введите дату в формате ДД.ММ.ГГГГ.");
        const iso = value.split(".").reverse().join("-");
        if (
          iso < "1900-01-01" ||
          iso > "2100-12-31" ||
          Number.isNaN(Date.parse(iso)) ||
          new Date(iso).toISOString().slice(0, 10) !== iso
        )
          throw new Error("Проверьте дату периода.");
        return iso;
      };
      const from = parse(form.elements.from.value),
        to = parse(form.elements.to.value);
      if (from && to && from > to)
        throw new Error("Начало периода позже конца.");
      form.querySelector(".error")?.remove();
      const rows = deposits.filter(
        (d) => (!from || d.opened >= from) && (!to || d.opened <= to),
      );
      $("report-result").innerHTML =
        `<section id="print-report"><h3>Сейф вкладов — отчёт</h3><p>Дата формирования: ${new Date().toLocaleString("ru-RU")}<br>Сформировал: ${escape(user.login)}<br>Период: ${from ? date(from) : "без ограничения"} — ${to ? date(to) : "без ограничения"}</p><div class="table-wrap"><table class="report-table"><thead><tr><th>Продукт</th><th>Дата</th><th>Сумма</th><th>Ставка</th><th>Срок</th><th>Доход</th></tr></thead><tbody>${rows.map((d) => `<tr><td data-label="Продукт">${escape(d.product)}</td><td data-label="Дата">${date(d.opened)}</td><td data-label="Сумма">${money(d.kopecks)}</td><td data-label="Ставка">${d.rateBasisPoints / 100} %</td><td data-label="Срок">${termLabel(d.months)}</td><td data-label="Доход">${money(interest(d))} ${d.months ? "за срок" : "за месяц (оценка)"}</td></tr>`).join("")}</tbody></table></div><p>Записей: ${rows.length}. Общая сумма: ${money(rows.reduce((s, d) => s + d.kopecks, 0))}.</p><p class="hint">Для бессрочных счетов приведена оценка за 1/12 года при неизменных сумме и ставке. Расчёт без капитализации.</p></section><div class="dialog-actions"><button class="secondary" id="print">Печать / сохранить PDF</button></div>`;
      $("print").onclick = () => window.print();
    } catch (error) {
      formError(form, error);
    }
  };
};
(async () => {
  try {
    user = (await api("me")).user;
    showUser();
    if (user) await loadDeposits();
  } catch (error) {
    toast("Не удалось подключиться к серверу. Обновите страницу.");
  }
})();
if (window.visualViewport) {
  const updateViewport = () =>
    document.documentElement.style.setProperty(
      "--viewport-height",
      `${Math.round(window.visualViewport.height)}px`,
    );
  window.visualViewport.addEventListener("resize", updateViewport);
  updateViewport();
}
