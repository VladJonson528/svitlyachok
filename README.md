# svitlyachok
Telegram-бот моніторингу відключень світла та графіків (ESP + Healthchecks.io + Cloudflare Worker + Google Apps Script)
Цей код підходить для ESP8266 (наприклад, Wemos D1 Mini / NodeMCU) або ESP32. Плата підключається до Wi-Fi і надсилає пінги на Healthchecks.io: коли є світло — шле звичайний пінг (наприклад, щохвилини), а коли живлення пропадає / Healthchecks перестає бачити пінги — спрацьовує сигнал down, а після відновлення — up.
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecure.h>

// Якщо використовуєте ESP32 — замініть два рядки вище на:
// #include <WiFi.h>
// #include <HTTPClient.h>

const char* WIFI_SSID     = "(тут має бути назва вашої Wi-Fi мережі)";
const char* WIFI_PASSWORD = "(тут має бути пароль від вашої Wi-Fi мережі)";

// Посилання Ping URL з Healthchecks.io (без /fail на кінці для звичайного пульсу)
const char* HEALTHCHECKS_PING_URL = "(тут має бути Ping URL вашої перевірки на Healthchecks.io)";

const unsigned long PING_INTERVAL_MS = 60000; // кожні 60 секунд
unsigned long lastPingMs = 0;

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long startAttempt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < 20000) {
    delay(500);
  }
}

void sendHealthcheckPing() {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure(); // спрощення для HTTPS на мікроконтролері

  HTTPClient http;
  if (http.begin(client, HEALTHCHECKS_PING_URL)) {
    http.GET();
    http.end();
  }
}

void setup() {
  Serial.begin(115200);
  connectWiFi();
  sendHealthcheckPing();
  lastPingMs = millis();
}

void loop() {
  connectWiFi();

  if (millis() - lastPingMs >= PING_INTERVAL_MS) {
    lastPingMs = millis();
    sendHealthcheckPing();
  }

  delay(100);
}
Як працює зв’язка ESP + Healthchecks: плата живиться від мережі (через блок живлення / зарядку). Поки світло є, ESP кожну хвилину стукає на HEALTHCHECKS_PING_URL. Коли світло зникає, пінги припиняються — Healthchecks фіксує падіння і викликає ваш вебхук ?status=down&key=..., а коли світло повертається і пінги відновлюються — викликає ?status=up&key=....
Код для Cloudflare Worker (cloudflare-worker/index.js)
Приймає запити від Telegram миттєво, відповідає 200 OK (щоб не було зациклень і повторів) та пересилає POST у Google Apps Script.
const GAS_URL = "(тут має бути посилання /exec вашого вебдодатка Google Apps Script)";

export default {
  async fetch(request, env, ctx) {
    if (request.method !== "POST") {
      return new Response("OK", { status: 200 });
    }

    const body = await request.text();

    ctx.waitUntil(
      (async () => {
        try {
          const res = await fetch(GAS_URL, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body,
            redirect: "follow",
          });
          if (!res.ok) {
            console.error("GAS response status:", res.status);
          }
        } catch (err) {
          console.error("GAS fetch error:", err);
        }
      })()
    );

    return new Response("OK", { status: 200 });
  },
};
Код для Google Apps Script (google-apps-script/Code.gs)
/**
 * Світлячок — Telegram-бот моніторингу відключень світла
 */

// ===================== НАЛАШТУВАННЯ =====================
const TARGET_QUEUE = "(тут має бути ваша черга відключень, наприклад 6.1)";
const ROE_URL = "(тут має бути посилання на сторінку графіків відключень вашого обленерго)";
const WEB_APP_URL = "(тут має бути посилання /exec вашого вебдодатка Google Apps Script)";
const WORKER_URL = "(тут має бути посилання на ваш Cloudflare Worker, наприклад https://імʼя-воркера.піддомен.workers.dev)";
const TZ = "Europe/Kyiv";
const REMIND_BEFORE_MIN = 30;
const HISTORY_SIZE = 10;

const PROPS = PropertiesService.getScriptProperties();

const MAIN_KEYBOARD = {
  keyboard: [
    [{ text: "💡 Чи є світло?" }, { text: "📅 Графік на сьогодні" }],
    [{ text: "📆 Графік на завтра" }, { text: "📜 Історія відключень" }]
  ],
  resize_keyboard: true,
  is_persistent: true
};

// ===================== ОДНОРАЗОВЕ НАЛАШТУВАННЯ =====================
function setupSecrets() {
  const NEW_BOT_TOKEN = "(тут має бути новий токен бота від @BotFather)";
  const CHAT_ID = "(тут має бути ваш числовий ID чату або групи в Telegram)";

  if (!NEW_BOT_TOKEN || NEW_BOT_TOKEN.indexOf("(тут") === 0) {
    throw new Error("Вкажіть токен бота від @BotFather у NEW_BOT_TOKEN");
  }
  if (!CHAT_ID || CHAT_ID.indexOf("(тут") === 0) {
    throw new Error("Вкажіть ваш CHAT_ID у setupSecrets()");
  }

  const hcKey = PROPS.getProperty("HC_KEY") || Utilities.getUuid().replace(/-/g, "");
  PROPS.setProperties({ BOT_TOKEN: NEW_BOT_TOKEN, CHAT_ID: String(CHAT_ID), HC_KEY: hcKey });
  cleanupOldReminders();

  Logger.log("✅ Секрети збережено. URL для Healthchecks:");
  Logger.log("Світло зникло (down): " + WEB_APP_URL + "?status=down&key=" + hcKey);
  Logger.log("Світло є (up):        " + WEB_APP_URL + "?status=up&key=" + hcKey);
  Logger.log("⚠️ Тепер зітріть токен із коду цієї функції!");
}

function setTelegramWebhook() {
  const url = "https://api.telegram.org/bot" + cfg_("BOT_TOKEN") + "/setWebhook" +
    "?url=" + encodeURIComponent(WORKER_URL) +
    "&drop_pending_updates=true" +
    "&allowed_updates=" + encodeURIComponent('["message"]');
  Logger.log(UrlFetchApp.fetch(url, { muteHttpExceptions: true }).getContentText());
}

function setupTrigger() {
  ScriptApp.getProjectTriggers()
    .filter(t => t.getHandlerFunction() === "updateAndCheckSchedule")
    .forEach(t => ScriptApp.deleteTrigger(t));
  ScriptApp.newTrigger("updateAndCheckSchedule").timeBased().everyMinutes(5).create();
  Logger.log("✅ Тригер створено: updateAndCheckSchedule кожні 5 хв");
}

function cleanupOldReminders() {
  const old = PROPS.getKeys().filter(k => k.indexOf("reminded_") === 0);
  old.forEach(k => PROPS.deleteProperty(k));
  Logger.log("Видалено старих нагадувань: " + old.length);
}

// ===================== TELEGRAM: КНОПКИ =====================
function doPost(e) {
  const ok = ContentService.createTextOutput("OK");
  try {
    const data = JSON.parse(e.postData.contents);
    const msg = data.message;
    if (!msg || !msg.text) return ok;
    if (String(msg.chat.id) !== cfg_("CHAT_ID")) return ok;

    const isNew = withLock_(() => {
      const last = parseInt(PROPS.getProperty("lastUpdateId") || "0", 10);
      if (data.update_id <= last) return false;
      PROPS.setProperty("lastUpdateId", String(data.update_id));
      return true;
    }, 10000);
    if (!isNew) return ok;

    handleCommand_(msg.text.trim());
  } catch (err) {
    safeSend_("⚠️ Помилка: " + err.message);
  }
  return ok;
}

function handleCommand_(text) {
  if (text.indexOf("/start") === 0) {
    sendTelegram_("👋 Привіт! Я Світлячок. Користуйся кнопками внизу 👇");
  } else if (text.indexOf("Чи є світло") !== -1) {
    sendCurrentStatus_();
  } else if (text.indexOf("завтра") !== -1) {
    sendScheduleFor_(1);
  } else if (text.indexOf("Графік") !== -1) {
    sendScheduleFor_(0);
  } else if (text.indexOf("Історія") !== -1) {
    sendPowerHistory_();
  } else {
    sendTelegram_("🤔 Не розумію. Користуйся кнопками внизу 👇");
  }
}

function sendCurrentStatus_() {
  const status = PROPS.getProperty("currentStatus");
  if (!status) {
    sendTelegram_("❔ Ще немає даних — чекаю на перший сигнал від Healthchecks.");
    return;
  }
  const lastTime = parseInt(PROPS.getProperty("lastChangeTime") || "0", 10);
  const dur = lastTime ? formatDuration_(Date.now() - lastTime) : "";
  const now = new Date();
  const nowMin = nowMinutes_(now);
  let intervals = [];
  try { intervals = getIntervalsFor_(now) || []; } catch (err) {}

  let msg;
  if (status === "up") {
    msg = "🟢 Зараз світло Є!";
    if (dur) msg += "\n⏱ Воно є вже " + dur + ".";
    const next = intervals.find(s => s.startMin > nowMin);
    if (next) msg += "\n📅 Наступне відключення за графіком: " + next.start + "–" + next.end + ".";
  } else {
    msg = "🔴 Зараз світла НЕМАЄ.";
    if (dur) msg += "\n⏱ Немає вже " + dur + ".";
    const active = intervals.find(s => nowMin >= s.startMin - 10 && nowMin < s.endMin);
    if (active) msg += "\n📅 За графіком має з'явитися о " + active.end + ".";
  }
  sendTelegram_(msg);
}

function sendScheduleFor_(dayOffset) {
  const now = new Date();
  const date = dayOffset ? tomorrow_(now) : now;
  const label = dayOffset ? "на завтра" : "на сьогодні";
  const intervals = getIntervalsFor_(date);

  if (intervals === null) {
    sendTelegram_("🕐 Графік " + label + " для черги " + TARGET_QUEUE + " ще не опубліковано.");
  } else if (intervals.length === 0) {
    sendTelegram_("🟢 " + (dayOffset ? "На завтра" : "На сьогодні") +
      " для черги " + TARGET_QUEUE + " відключень не заплановано.");
  } else {
    sendTelegram_(formatScheduleMessage_("📅 Графік " + label + " (черга " + TARGET_QUEUE + ")", intervals));
  }
}

function sendPowerHistory_() {
  const history = readJson_("powerHistory", []);
  if (!history.length) {
    sendTelegram_("📜 Історія поки порожня — ще не було зафіксованих подій.");
    return;
  }
  sendTelegram_("📜 Останні події:\n\n" + history.join("\n"));
}

// ===================== HEALTHCHECKS: СВІТЛО ЗНИКЛО / З'ЯВИЛОСЯ =====================
function doGet(e) {
  const ok = ContentService.createTextOutput("OK");
  try {
    const p = (e && e.parameter) || {};
    if (p.status !== "down" && p.status !== "up") return ok;
    if (!p.key || p.key !== PROPS.getProperty("HC_KEY")) return ok;

    const now = new Date();
    let intervals = [];
    try { intervals = getIntervalsFor_(now) || []; } catch (err) {}

    withLock_(() => handlePowerChange_(p.status, now, intervals), 25000);
  } catch (err) {
    safeSend_("⚠️ Помилка обробки сигналу: " + err.message);
  }
  return ok;
}

function handlePowerChange_(status, now, intervals) {
  if (PROPS.getProperty("currentStatus") === status) return;

  const lastTime = parseInt(PROPS.getProperty("lastChangeTime") || "0", 10);
  const dur = lastTime ? formatDuration_(now.getTime() - lastTime) : "";
  PROPS.setProperties({ currentStatus: status, lastChangeTime: String(now.getTime()) });

  const timeStr = Utilities.formatDate(now, TZ, "HH:mm");
  const dateTimeStr = Utilities.formatDate(now, TZ, "dd.MM HH:mm");
  const nowMin = nowMinutes_(now);

  const history = readJson_("powerHistory", []);
  history.unshift(status === "down"
    ? "🔴 " + dateTimeStr + " — зникло" + (dur ? " (було " + dur + ")" : "")
    : "🟢 " + dateTimeStr + " — з'явилося" + (dur ? " (не було " + dur + ")" : ""));
  PROPS.setProperty("powerHistory", JSON.stringify(history.slice(0, HISTORY_SIZE)));

  let message;
  if (status === "down") {
    message = "🔴 Світло зникло близько " + timeStr + ".";
    if (dur) message += "\nСвітло було " + dur + ".";
    const active = intervals.find(s => nowMin >= s.startMin - 10 && nowMin < s.endMin);
    message += active
      ? "\n📅 За графіком світло має з'явитися о " + active.end + "."
      : "\n⚠️ Відключення поза графіком — зараз світло мало бути.";
  } else {
    message = "🟢 Світло повернулося о " + timeStr + "! 🎉";
    if (dur) message += "\nНе було " + dur + ".";
    const next = intervals.find(s => s.startMin > nowMin);
    if (next) message += "\n📅 Наступне відключення за графіком: " + next.start + "–" + next.end + ".";
  }
  sendTelegram_(message);
}

// ===================== ФОНОВА ПЕРЕВІРКА (тригер кожні 5 хв) =====================
function updateAndCheckSchedule() {
  const now = new Date();
  const tmr = tomorrow_(now);
  let today = null, tomorrow = null, fetchOk = false, errMsg = "";

  try {
    const html = fetchRoeHtml_();
    today = parseSchedule_(html, now);
    tomorrow = parseSchedule_(html, tmr);
    fetchOk = true;
  } catch (err) {
    errMsg = err.message;
  }

  withLock_(() => {
    trackFetchResult_(fetchOk, errMsg);
    if (fetchOk) {
      PROPS.setProperty("fetchedAt", String(Date.now()));
      processToday_(today, now);
      processTomorrow_(tomorrow, tmr);
    }
    sendReminders_(now);
  }, 25000);
}

function processToday_(today, now) {
  const ds = dateKey_(now);
  const savedDate = PROPS.getProperty("scheduleDate");
  const savedJson = PROPS.getProperty("scheduleJson");
  const newJson = JSON.stringify(today);
  const header = "📅 Графік на сьогодні (черга " + TARGET_QUEUE + ")";

  if (savedDate !== ds) {
    const announced = PROPS.getProperty("tomorrowDate") === ds && PROPS.getProperty("tomorrowJson") === newJson;
    PROPS.setProperties({ scheduleDate: ds, scheduleJson: newJson });
    if (!announced && today && today.length) sendTelegram_(formatScheduleMessage_(header, today));
    return;
  }

  if (today === null || savedJson === newJson) return;
  const prev = JSON.parse(savedJson || "null");
  PROPS.setProperty("scheduleJson", newJson);

  if (today.length) {
    sendTelegram_(formatScheduleMessage_(
      prev && prev.length ? "🔄 Увага! Графік на сьогодні оновився (черга " + TARGET_QUEUE + ")" : header, today));
  } else if (prev && prev.length) {
    sendTelegram_("🔄 Графік оновився: на сьогодні відключення для черги " + TARGET_QUEUE + " скасовано! 🎉");
  }
}

function processTomorrow_(tomorrow, tmr) {
  if (tomorrow === null) return;
  const ds = dateKey_(tmr);
  const savedDate = PROPS.getProperty("tomorrowDate");
  const savedJson = PROPS.getProperty("tomorrowJson");
  const newJson = JSON.stringify(tomorrow);
  if (savedDate === ds && savedJson === newJson) return;

  const prev = savedDate === ds ? JSON.parse(savedJson || "null") : null;
  PROPS.setProperties({ tomorrowDate: ds, tomorrowJson: newJson });

  if (tomorrow.length) {
    sendTelegram_(formatScheduleMessage_(prev && prev.length
      ? "🔄 Графік на завтра оновився (черга " + TARGET_QUEUE + ")"
      : "📆 Графік на завтра (черга " + TARGET_QUEUE + ")", tomorrow));
  } else if (prev && prev.length) {
    sendTelegram_("🔄 На завтра відключення для черги " + TARGET_QUEUE + " скасовано! 🎉");
  }
}

function sendReminders_(now) {
  const nowMin = nowMinutes_(now);
  const ds = dateKey_(now);
  const tds = dateKey_(tomorrow_(now));
  const todayList = PROPS.getProperty("scheduleDate") === ds ? (readJson_("scheduleJson", null) || []) : [];
  const tmrList = PROPS.getProperty("tomorrowDate") === tds ? (readJson_("tomorrowJson", null) || []) : [];
  const todayEndsAtMidnight = todayList.some(s => s.endMin >= 1440);

  const candidates = [];
  todayList.forEach(s => candidates.push({ s: s, key: ds + "_" + s.start, diff: s.startMin - nowMin }));
  tmrList.forEach(s => {
    if (s.startMin === 0 && todayEndsAtMidnight) return;
    candidates.push({ s: s, key: tds + "_" + s.start, diff: s.startMin + 1440 - nowMin });
  });

  const sent = readJson_("sentReminders", []);
  let changed = false;
  candidates.forEach(c => {
    if (c.diff < 1 || c.diff > REMIND_BEFORE_MIN + 5 || sent.indexOf(c.key) !== -1) return;
    const ok = sendTelegram_("⏰ Через " + c.diff + " хв (о " + c.s.start + ") за графіком вимкнуть світло — до " +
      c.s.end + ", черга " + TARGET_QUEUE + ".\nВстигніть зарядити телефон 🔋");
    if (ok) { sent.push(c.key); changed = true; }
  });
  if (changed) PROPS.setProperty("sentReminders", JSON.stringify(sent.slice(-30)));
}

function trackFetchResult_(ok, errMsg) {
  const fails = parseInt(PROPS.getProperty("fetchFails") || "0", 10);
  if (ok) {
    if (fails >= 3) sendTelegram_("✅ Сайт ROE знову доступний, графік оновлюється.");
    if (fails) PROPS.setProperty("fetchFails", "0");
  } else {
    PROPS.setProperty("fetchFails", String(fails + 1));
    if (fails + 1 === 3) sendTelegram_("⚠️ Вже ~15 хв не вдається отримати графік з сайту ROE.\n" + errMsg);
  }
}

// ===================== ПАРСЕР САЙТУ ROE =====================
function fetchRoeHtml_() {
  const res = UrlFetchApp.fetch(ROE_URL, { muteHttpExceptions: true, followRedirects: true });
  const code = res.getResponseCode();
  if (code !== 200) throw new Error("Сайт ROE відповів кодом " + code);
  return res.getContentText();
}

function parseSchedule_(html, date) {
  const dateStr = Utilities.formatDate(date, TZ, "dd.MM.yyyy");
  const rows = (html.match(/<tr[\s\S]*?<\/tr>/gi) || [])
    .map(r => (r.match(/<t[hd][\s\S]*?<\/t[hd]>/gi) || []).map(cellText_));

  let queueIdx = -1, headerLen = 0, hasDateHeader = false;
  for (let i = 0; i < rows.length; i++) {
    const cells = rows[i];
    const j = cells.indexOf(TARGET_QUEUE);
    if (j !== -1 && cells.indexOf("1.1") !== -1) {
      queueIdx = j;
      headerLen = cells.length;
      hasDateHeader = cells[0].toLowerCase().indexOf("дат") !== -1;
      break;
    }
  }
  if (queueIdx === -1) {
    throw new Error("Не знайдено колонку черги " + TARGET_QUEUE + " — можливо, змінилася верстка сайту");
  }

  const dateRe = new RegExp("(^|\\D)" + dateStr.replace(/\./g, "\\.") + "(\\D|$)");
  for (let i = 0; i < rows.length; i++) {
    const cells = rows[i];
    if (!cells.some(c => dateRe.test(c))) continue;
    const offset = cells.length - headerLen;
    const col = (offset === 0 || offset === 1) ? queueIdx + offset : (hasDateHeader ? queueIdx : queueIdx + 1);
    if (col >= cells.length) continue;
    return parseIntervals_(cells[col]);
  }
  return null;
}

function cellText_(html) {
  return html
    .replace(/<br\s*\/?>/gi, " ")
    .replace(/<[^>]+>/g, " ")
    .replace(/&nbsp;|&#160;/gi, " ")
    .replace(/&ndash;|&mdash;|&#8211;|&#8212;/gi, "-")
    .replace(/&amp;/gi, "&")
    .replace(/\s+/g, " ")
    .trim();
}

function parseIntervals_(text) {
  const re = /(\d{1,2}):(\d{2})\s*[-–—]\s*(\d{1,2}):(\d{2})/g;
  const list = [];
  let m;
  while ((m = re.exec(text)) !== null) {
    const s = parseInt(m[1], 10) * 60 + parseInt(m[2], 10);
    let e = parseInt(m[3], 10) * 60 + parseInt(m[4], 10);
    if (e <= s) e = 1440;
    list.push({ startMin: s, endMin: Math.min(e, 1440) });
  }
  list.sort((a, b) => a.startMin - b.startMin);

  const merged = [];
  list.forEach(it => {
    const last = merged[merged.length - 1];
    if (last && it.startMin <= last.endMin) last.endMin = Math.max(last.endMin, it.endMin);
    else merged.push({ startMin: it.startMin, endMin: it.endMin });
  });
  return merged.map(it => ({
    start: minToTime_(it.startMin), end: minToTime_(it.endMin),
    startMin: it.startMin, endMin: it.endMin
  }));
}

function getIntervalsFor_(date) {
  const ds = dateKey_(date);
  const cached = PROPS.getProperty("scheduleDate") === ds ? "scheduleJson"
               : PROPS.getProperty("tomorrowDate") === ds ? "tomorrowJson" : null;
  const fresh = Date.now() - parseInt(PROPS.getProperty("fetchedAt") || "0", 10) < 10 * 60 * 1000;
  if (cached && fresh) return readJson_(cached, null);
  try {
    return parseSchedule_(fetchRoeHtml_(), date);
  } catch (err) {
    if (cached) return readJson_(cached, null);
    throw err;
  }
}

// ===================== ФОРМАТУВАННЯ =====================
function formatScheduleMessage_(header, intervals) {
  let row1 = "", row2 = "";
  for (let h = 0; h < 24; h++) {
    const hs = h * 60, he = hs + 60;
    const off = intervals.reduce((sum, s) =>
      sum + Math.max(0, Math.min(he, s.endMin) - Math.max(hs, s.startMin)), 0);
    const sq = off >= 60 ? "🟥" : off > 0 ? "🟨" : "🟩";
    if (h < 12) row1 += sq; else row2 += sq;
  }
  const total = intervals.reduce((sum, s) => sum + s.endMin - s.startMin, 0);
  const list = intervals.map(s => "🔴 " + s.start + "–" + s.end + " без світла").join("\n");
  return header + "\n\n00–12: " + row1 + "\n12–24: " + row2 +
    "\n🟥 немає  🟨 частково  🟩 є\n\n" + list +
    "\n\n⏱ Всього без світла: " + formatDuration_(total * 60000);
}

function formatDuration_(diffMs) {
  const totalMinutes = Math.max(0, Math.floor(diffMs / 60000));
  const hours = Math.floor(totalMinutes / 60);
  const minutes = totalMinutes % 60;
  if (hours > 0 && minutes === 0) return hours + " год";
  return hours > 0 ? hours + " год " + minutes + " хв" : minutes + " хв";
}

// ===================== ДОПОМІЖНЕ =====================
function sendTelegram_(text) {
  try {
    const res = UrlFetchApp.fetch("https://api.telegram.org/bot" + cfg_("BOT_TOKEN") + "/sendMessage", {
      method: "post",
      contentType: "application/json",
      muteHttpExceptions: true,
      payload: JSON.stringify({ chat_id: cfg_("CHAT_ID"), text: text, reply_markup: MAIN_KEYBOARD })
    });
    if (res.getResponseCode() !== 200) {
      Logger.log("Telegram error " + res.getResponseCode() + ": " + res.getContentText());
      return false;
    }
    return true;
  } catch (err) {
    Logger.log("Telegram exception: " + err.message);
    return false;
  }
}

function safeSend_(text) { sendTelegram_(text); }

function cfg_(key) {
  const v = PROPS.getProperty(key);
  if (!v) throw new Error("Не задано " + key + " — запусти setupSecrets()");
  return v;
}

function withLock_(fn, waitMs) {
  const lock = LockService.getScriptLock();
  if (!lock.tryLock(waitMs || 20000)) return undefined;
  try { return fn(); } finally { lock.releaseLock(); }
}

function readJson_(key, fallback) {
  try {
    const raw = PROPS.getProperty(key);
    return raw ? JSON.parse(raw) : fallback;
  } catch (err) { return fallback; }
}

function dateKey_(date) { return Utilities.formatDate(date, TZ, "yyyy-MM-dd"); }
function tomorrow_(date) { return new Date(date.getTime() + 24 * 3600 * 1000); }
function nowMinutes_(date) {
  return parseInt(Utilities.formatDate(date, TZ, "H"), 10) * 60 +
         parseInt(Utilities.formatDate(date, TZ, "m"), 10);
}
function minToTime_(m) {
  return String(Math.floor(m / 60)).padStart(2, "0") + ":" + String(m % 60).padStart(2, "0");
}

function diagnose() {
  const p = PropertiesService.getScriptProperties();
  const token = p.getProperty("BOT_TOKEN");
  Logger.log("BOT_TOKEN: " + (token ? "є ✅" : "❌ НЕМАЄ — запусти setupSecrets"));
  Logger.log("CHAT_ID: " + (p.getProperty("CHAT_ID") || "❌ НЕМАЄ"));
  Logger.log("HC_KEY: " + (p.getProperty("HC_KEY") ? "є ✅" : "❌ НЕМАЄ"));
  Logger.log("Тригери: " + (ScriptApp.getProjectTriggers().map(t => t.getHandlerFunction()).join(", ") || "❌ немає"));
  if (!token) return;
  const info = JSON.parse(UrlFetchApp.fetch(
    "https://api.telegram.org/bot" + token + "/getWebhookInfo", { muteHttpExceptions: true }).getContentText());
  const r = info.result || {};
  Logger.log("Webhook URL: " + (r.url || "не задано"));
  Logger.log("Повідомлень у черзі: " + r.pending_update_count);
  Logger.log("Остання помилка: " + (r.last_error_message || "немає"));
  Logger.log("Тестове повідомлення: " + (sendTelegram_("🔧 Тест зв'язку") ? "надіслано ✅" : "❌ не вдалося"));
}
# Світлячок — Telegram-бот моніторингу світла та графіків відключень

Бот відстежує наявність електроенергії за допомогою **ESP-плати + Healthchecks.io**, перевіряє графіки відключень на сьогодні та завтра, надсилає нагадування та веде історію подій у Telegram.

## Як це працює
1. **ESP-плата** підключена до Wi-Fi та щохвилини надсилає пінг на **Healthchecks.io**. Коли світло зникає — пінги зупиняються, коли з’являється — відновлюються.
2. **Healthchecks.io** викликає вебхук Google Apps Script (`?status=down&key=...` або `?status=up&key=...`), записує подію в історію та надсилає сповіщення в Telegram.
3. **Cloudflare Worker** приймає `POST`-запити від Telegram і миттєво повертає `200 OK`, щоб уникнути повторів і зациклень, пересилаючи дані в Google Apps Script.
4. **Google Apps Script** кожні 5 хвилин перевіряє графік на сайті обленерго, попереджає про зміни та надсилає нагадування перед відключенням.

## Покрокове налаштування

### Крок 1. Створюємо бота в Telegram
1. Відкрийте `@BotFather` у Telegram та виконайте `/newbot`.
2. Збережіть отриманий **токен бота**.
3. Дізнайтеся свій числовий **Chat ID** (наприклад, через `@userinfobot`).

### Крок 2. Налаштовуємо Google Apps Script
1. Перейдіть на [script.google.com](https://script.google.com) і створіть новий проєкт.
2. Скопіюйте туди код із `google-apps-script/Code.gs` та замініть значення в дужках:
   - `TARGET_QUEUE` — ваша черга;
   - `ROE_URL` — сторінка з графіками вашого обленерго;
   - `WEB_APP_URL` та `WORKER_URL` — підставите після розгортання (кроки 3 і 4).
3. У функції `setupSecrets()` тимчасово вкажіть токен бота і `CHAT_ID`, збережіть (`Ctrl + S`) та запустіть `setupSecrets`.
4. Скопіюйте з журналу (`Execution log`) згенеровані посилання для Healthchecks (`down` та `up` із `&key=...`), а потім **зітріть токен із коду** і натисніть `Ctrl + S`.
5. Натисніть **Deploy → New deployment → Web app**, виберіть **Execute as: Me** та **Who has access: Anyone**, розгорніть і скопіюйте посилання `/exec`. Вставте його у `WEB_APP_URL` і `GAS_URL` (у Cloudflare Worker).

### Крок 3. Налаштовуємо Cloudflare Worker
1. У панелі Cloudflare створіть новий Worker.
2. Вставте код із `cloudflare-worker/index.js` та вкажіть ваше посилання `/exec` у `GAS_URL`.
3. Збережіть і задеплойте Worker, скопіюйте його адресу `https://...workers.dev` та вставте у `WORKER_URL` в Google Apps Script.
4. Оновіть розгортання в Google Apps Script (**Deploy → Manage deployments → Edit → New version → Deploy**).
5. У редакторі Google Apps Script запустіть функції `setTelegramWebhook`, `setupTrigger` та `diagnose`.

### Крок 4. Налаштовуємо Healthchecks.io та ESP-плату
1. Створіть перевірку на [healthchecks.io](https://healthchecks.io) (наприклад, період 1 хв, grace period 1–2 хв).
2. У налаштуваннях інтеграцій / вебхуків Healthchecks додайте URL для подій **Down** і **Up**, які ви отримали на кроці 2.
3. Відкрийте `esp/svitlyachok_esp.ino` в Arduino IDE, вкажіть `WIFI_SSID`, `WIFI_PASSWORD` та `HEALTHCHECKS_PING_URL`, прошийте плату та підключіть її до живлення.
