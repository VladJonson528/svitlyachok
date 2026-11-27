Як це працює
1. ESP-плата підключена до Wi-Fi та щохвилини надсилає пінг на Healthchecks.io. Коли світло зникає — пінги припиняються, коли з’являється — відновлюються.
2. Healthchecks.io викликає вебхук Google Apps Script (?status=down&key=... або ?status=up&key=...), записує подію в історію та надсилає сповіщення в Telegram.
3. Cloudflare Worker приймає POST-запити від Telegram і миттєво повертає 200 OK, щоб уникнути повторів і зациклень, пересилаючи дані в Google Apps Script.
4. Google Apps Script кожні 5 хвилин перевіряє графік на сайті обленерго, сповіщає про зміни та надсилає нагадування перед відключенням.
Покрокове налаштування
Крок 1. Створюємо бота в Telegram
1. Відкрийте @BotFather у Telegram та створіть нового бота командою /newbot.
2. Скопіюйте отриманий токен бота.
3. Дізнайтеся свій числовий Chat ID (наприклад, через @userinfobot).
Крок 2. Налаштовуємо Google Apps Script
1. Перейдіть на script.google.com і створіть новий проєкт.
2. Вставте код із файлу google-apps-script/Code.gs та замініть значення в дужках на свої:
TARGET_QUEUE — ваша черга відключень;
ROE_URL — посилання на сторінку графіків вашого обленерго;
WEB_APP_URL і WORKER_URL — впишете після розгортання (кроки 2.5 та 3.2).
3. У функції setupSecrets() тимчасово вкажіть токен бота і CHAT_ID, збережіть проєкт (Ctrl + S) та запустіть setupSecrets.
4. Скопіюйте з журналу (Execution log) згенеровані посилання для Healthchecks (down та up із &key=...), після чого зітріть токен із коду і натисніть Ctrl + S.
5. Натисніть Deploy → New deployment → Web app, виберіть Execute as: Me та Who has access: Anyone, розгорніть і скопіюйте посилання /exec. Вставте його у WEB_APP_URL і в GAS_URL у cloudflare-worker/index.js.
Крок 3. Налаштовуємо Cloudflare Worker
1. У панелі Cloudflare створіть новий Worker.
2. Вставте код із файлу cloudflare-worker/index.js і вкажіть ваше посилання /exec у GAS_URL.
3. Збережіть і задеплойте Worker, скопіюйте його адресу (https://...workers.dev) та вставте у WORKER_URL в Google Apps Script.
4. Оновіть розгортання в Google Apps Script (Deploy → Manage deployments → Edit → New version → Deploy).
5. У редакторі Google Apps Script запустіть функції setTelegramWebhook, setupTrigger та diagnose.
Крок 4. Налаштовуємо Healthchecks.io та ESP-плату
1. Створіть перевірку на healthchecks.io (наприклад, період 1 хв, grace period 1–2 хв) та скопіюйте її Ping URL.
2. У налаштуваннях інтеграцій / вебхуків Healthchecks додайте URL для подій Down та Up, які ви отримали на кроці 2.4.
3. Відкрийте esp/svitlyachok_esp.ino в Arduino IDE, замініть значення в дужках на WIFI_SSID, WIFI_PASSWORD та HEALTHCHECKS_PING_URL, прошийте плату та підключіть її до живлення.