/* SPDX-License-Identifier: MIT
 * The page in the device's language. English is the page as written; each word of it has its
 * Russian here, in the device's own terms (components/words/words.c, the strings of Settings
 * and About). A text with {0} is a pattern: the parts are carried over as they are. Names are
 * not translated: Wi-Fi, OTA, SSID, NTP, ESP-IDF, the typefaces.
 *
 * What the page shows is translated where it stands: the markup at the start and whatever
 * scripts or device answers put there later, a whole text at a time. What scripts build of
 * parts goes through t(). An element with translate="no" is left as is: the log, the
 * device's own names. */
"use strict";

const RUSSIAN = {
  "Auto-update": "Автообновление",
  "Wi-Fi network": "Сеть Wi-Fi", "Scan networks": "Найти сети",
  "Choose a network": "Выберите сеть", "Enter network name": "Ввести название сети",
  "No networks found.": "Сети не найдены.",
  "Wi-Fi is busy. Try again shortly.": "Wi-Fi занят. Повторите чуть позже.",
  "Could not scan networks. Try again.": "Не удалось найти сети. Повторите попытку.",
  /* recovery updates */
  "Downloading firmware.": "Скачивание прошивки.",
  "Entering recovery.": "Переход в восстановление.",
  "Enter recovery": "Войти в recovery",
  "Entering recovery": "Переход в recovery",
  "Download perinkpheral.bin from the latest GitHub release, then click Device > Enter recovery and install the file.":
    "Скачайте perinkpheral.bin из последнего релиза на GitHub, затем нажмите «Устройство > Войти в recovery» и установите файл.",
  "Checking the new firmware.": "Проверка новой прошивки.",
  "Update stopped": "Обновление остановлено",
  "Invalid image size.": "Недопустимый размер прошивки.",
  "Image is for another partition table. Flash over USB.": "Прошивка предназначена для другой разметки памяти. Установите её по USB.",
  "Unsupported firmware update protocol.": "Неподдерживаемый протокол обновления прошивки.",
  "Firmware download failed. Try again after publication finishes.": "Не удалось скачать прошивку. Повторите после завершения публикации.",
  "Recovery not found. Check the address on the device screen.": "Восстановление недоступно. Проверьте адрес на экране устройства.",
  "Firmware did not start. Open recovery to try again.": "Прошивка не запустилась. Откройте восстановление для повторной попытки.",
  "Upload stopped in recovery. Choose a file and confirm again.": "Загрузка остановилась. Выберите файл в восстановлении и подтвердите ещё раз.",
  "A different firmware started. The uploaded image was not confirmed.": "Запустилась другая прошивка. Загруженный образ не был подтверждён.",
  "Device not found. Check its screen and reconnect to its Wi-Fi if needed.": "Устройство не найдено. Проверьте его экран и при необходимости подключитесь к его Wi-Fi.",
  "Firmware is being published. Check again shortly.": "Прошивка публикуется. Проверьте ещё раз чуть позже.",
  "Firmware download size does not match the release. Try again.": "Размер скачанной прошивки не совпадает с релизом. Повторите загрузку.",
  "Could not check the firmware download. Try again.": "Не удалось проверить доступность прошивки. Повторите попытку.",
  "Restart device?": "Перезагрузить устройство?",
  "Screenshot": "Снимок экрана", "Previous month": "Предыдущий месяц", "Next month": "Следующий месяц",
  "Hours": "Часы", "Minutes": "Минуты", "Done": "Готово", "Screenshot failed.": "Не удалось сделать снимок.",
  "Logging enabled": "Журналирование включено",
  "Log level": "Уровень логирования",
  "Warnings": "Предупреждения", "Information": "Информация",
  "Queued": "В очереди", "{0} queued.": "{0} в очереди.",
  "Updating {0}…": "Обновляем {0}…", "Installing {0}…": "Устанавливаем {0}…",
  "Waiting for app installation.": "Ожидание установки приложения.",
  "{0} updated to {1}.": "Приложение {0} обновлено до {1}.",
  /* the menu and the sections */
  "Apps": "Приложения", "Device": "Устройство", "Control": "Управление", "Settings": "Настройки",
  "Credits": "Лицензии",

  /* apps */
  "Add app": "Добавить приложение", "Sources": "Источники", "Catalog": "Каталог",
  "Installed apps": "Мои приложения", "name": "название",
  "Latest": "Последняя", "{0} - up to date": "{0} - актуальна", "Default": "По умолчанию",
  "Install": "Установить", "Update": "Обновить", "Update all": "Обновить все", "Installed": "Установлено", "Remove": "Удалить", "Set up": "Настроить",
  "Sort": "Сортировка",
  "Info": "Сведения", "Loading": "Загрузка", "Loading...": "Загрузка...",
  "Unavailable": "Недоступно",
  "Could not load.": "Не удалось загрузить.",
  "Update needs firmware {0}": "Для обновления нужна прошивка {0}",
  "Remove {0}? Settings are kept while there is space.": "Удалить {0}? Настройки сохранятся, пока хватает места.",
  "{0} requests system access.": "{0} запрашивает системный доступ.",
  "{0} trusts its own certificate authority: {1}.": "{0} доверяет своему центру сертификации: {1}.",
  "{0} trusts its own certificate authorities: {1}.": "{0} доверяет своим центрам сертификации: {1}.",
  "Source unavailable: {0}": "Источник недоступен: {0}",
  "Unchanged": "Без изменений", "Not set": "Не задано",
  "Allow pop-ups for this page.": "Разрешите всплывающие окна для этой страницы.",
  "Filled in. Save to apply.": "Заполнено. Сохраните, чтобы применить.",
  "Nothing to fill in.": "Нечего заполнять.",
  "Select a place from the list.": "Выберите место из списка.",
  /* what an application is */
  "Name": "Название", "Version": "Версия", "Connects to": "Подключается к", "Nothing": "Никуда",
  "Updates": "Обновления", "On request": "По запросу", "None": "Нет",
  "Starts with device": "Запуск с устройством", "System access": "Системный доступ",
  "Writes files": "Запись файлов", "Set by the user": "Задано пользователем", "Yes, 32 KB": "Да, 32 КБ", "Yes": "Да", "No": "Нет",
  "Own certificate authorities": "Свои центры сертификации", "Screen": "Экран", "Full": "Весь",
  "With header": "С заголовком", "Set up page": "Страница настройки",
  "Every {0}": "Каждые {0}", "settings kept": "настройки сохранены", "needs firmware {0}": "нужна прошивка {0}",
  "not set": "не задано",

  /* the device */
  "Firmware": "Прошивка", "Built": "Сборка", "Time": "Время", "Uptime": "Время работы",
  "Reset reason": "Причина перезапуска", "Last fault": "Последний сбой", "Language": "Язык",
  "Network": "Сеть", "IP address": "IP-адрес", "Hostname": "Имя хоста",
  "Memory": "Память", "Free": "Свободно", "Lowest": "Минимум", "Largest block": "Наибольший блок",
  "Errors": "Ошибки", "App area": "Область приложений", "Storage": "Хранилище", "Error": "Ошибка",
  "{0} (verifying)": "{0} (проверка)", "Code {0}": "Код {0}",
  "{0} refused": "отказов: {0}", "{0} failed": "сбоев выделения: {0}",
  "Power on": "Включение", "Reset pin": "Кнопка сброса", "Restart": "Перезагрузить",
  "Restarted": "Перезагрузка",
  "Fault": "Сбой", "Interrupt watchdog": "Watchdog прерываний", "Task watchdog": "Watchdog задач",
  "Abort": "Аварийная остановка", "Memory fault": "Ошибка памяти", "Illegal instruction": "Недопустимая инструкция",
  "Breakpoint": "Точка останова", "Stack overflow": "Переполнение стека",
  "Watchdog": "Watchdog", "Wake from sleep": "Выход из сна", "Brownout": "Просадка питания",
  "Online": "В сети", "Connecting": "Подключение", "Setup mode": "Настройка", "Not connected": "Нет сети",
  "{0} KB": "{0} КБ", "{0} of {1}": "{0} из {1}",
  "{0} d {1} h": "{0} д {1} ч", "{0} h {1} min": "{0} ч {1} мин", "{0} min": "{0} мин",
  "{0} h": "{0} ч", "{0} s": "{0} с",
  "Check for updates": "Проверить обновления",
  "Custom firmware": "Своя прошивка", "Choose file": "Выбрать файл", "No file chosen": "Файл не выбран",
  "Log": "Журнал", "Refresh": "Обновить", "Follow": "Следить", "Reset": "Сброс",
  "Search": "Поиск", "Clear": "Очистить", "Device log": "Журнал устройства",
  "tag, text, address": "источник, текст, адрес", "restart": "перезапуск",
  "Nothing found.": "Ничего не найдено.", "Empty.": "Пусто.",
  "Factory reset": "Сбросить к заводским настройкам",
  "No releases.": "Нет релизов.", "Up to date.": "Обновлений нет.", "Update to {0}?": "Обновить до {0}?",
  "GitHub unreachable.": "GitHub недоступен.",
  "Factory reset? Device settings and saved application values will be erased. Installed applications and their files will remain.":
    "Сбросить к заводским настройкам? Настройки устройства и сохранённые значения приложений будут стёрты. Установленные приложения и их файлы останутся.",
  /* a firmware on its way */
  "Updating": "Обновление", "Restarting": "Перезагрузка", "Confirm on the device.": "Подтвердите на устройстве.",
  "Installing.": "Установка.", "Waiting for the device.": "Ожидание устройства.",
  "Back online.": "Снова в сети.", "Device not found.": "Устройство не найдено.",
  "Reload": "Обновить страницу",
  "Perinkpheral is saving battery": "Perinkpheral в режиме экономии батареи",
  "Press BACK to wake the device": "Нажмите кнопку BACK, чтобы разбудить устройство",

  /* control */
  "Up": "Вверх", "Down": "Вниз", "Back": "Назад", "Hold: long press": "Удерживать: долгое нажатие",
  "The device's screen": "Экран устройства",

  /* settings */
  "General": "Основные", "Display": "Экран", "Device name": "Название",
  "Default app": "Приложение по умолчанию", "Menu timeout": "Время ожидания",
  "Power saving": "Экономия батареи", "Disabled": "Выкл", "Always": "Всегда", "Auto": "Авто",
  "Date and time": "Дата и время",
  "NTP server": "NTP-сервер", "Detect": "Определить",
  "Set": "Установить", "Time zone": "Часовой пояс", "Automatic": "Автоматически", "Custom": "Свой",
  "Font": "Шрифт", "Full refresh": "Полное обновление", "Every update": "Каждое обновление",
  "Every {0} updates": "Каждые {0}", "Never": "Никогда", "Min. interval, s": "Мин. интервал, с",
  "Forced refresh, h": "Принудительное обновление, ч", "Fast refresh": "Быстрое обновление",
  "Dithering": "Дизеринг", "Clock in header": "Часы в заголовке",
  "Change network": "Другая сеть", "Password": "Пароль", "Connect": "Подключить",
  "Glyph packs": "Пакеты глифов", "Catalog unavailable.": "Каталог недоступен.",
  "1 min": "1 мин", "5 min": "5 мин", "15 min": "15 мин", "30 min": "30 мин", "1 h": "1 ч",

  /* the languages, as the device names them */
  "English": "Английский", "Russian": "Русский", "Ukrainian": "Украинский", "Belarusian": "Белорусский",
  "Serbian": "Сербский", "Bulgarian": "Болгарский", "Kazakh": "Казахский", "Greek": "Греческий",
  "German": "Немецкий", "French": "Французский", "Spanish": "Испанский", "Italian": "Итальянский",
  "Portuguese": "Португальский", "Dutch": "Нидерландский", "Polish": "Польский", "Czech": "Чешский",
  "Slovak": "Словацкий", "Hungarian": "Венгерский", "Romanian": "Румынский", "Turkish": "Турецкий",
  "Swedish": "Шведский", "Danish": "Датский", "Norwegian": "Норвежский", "Finnish": "Финский",
  "Lithuanian": "Литовский", "Latvian": "Латышский", "Estonian": "Эстонский",
  "Nordic": "Скандинавские", "Baltic": "Балтийские",
  /* the glyph packs */
  "Extended Latin": "Расширенная латиница", "Cyrillic": "Кириллица",

  /* credits */
  "The project": "Проект", "Author": "Автор", "License": "Лицензия", "Firmware and SDK": "Прошивка и SDK",
  "Applications": "Приложения", "In the firmware": "В прошивке", "Component": "Компонент",
  "Typefaces": "Шрифты", "Typeface": "Шрифт",
  "The Soft Type Project Authors; Cyrillic added": "The Soft Type Project Authors; кириллица добавлена",

  /* dialogs, and what a button says while its work is under way */
  "Cancel": "Отмена", "Close": "Закрыть", "Save": "Сохранить", "Add": "Добавить",
  "Saving": "Сохранение", "Saved": "Сохранено", "Installing": "Установка", "Removing": "Удаление",
  "Removed": "Удалено", "Updated": "Обновлено", "Connected": "Подключено", "Resetting": "Сброс",
  "Setting": "Установка", "Checking": "Проверка",

  /* the device's answers */
  "Previous update is being verified.": "Проверка предыдущего обновления.",
  "Recovery image unavailable. Restore it over USB.": "Образ recovery недоступен. Восстановите его по USB.",
  "Enter recovery before uploading firmware.": "Войдите в recovery перед загрузкой прошивки.",
  "Invalid project name.": "Неверное название проекта.",
  "Invalid image.": "Неверный образ прошивки.", "Image too large.": "Образ прошивки слишком большой.",
  "Image is incompatible with this chip revision.": "Образ прошивки несовместим с этой ревизией чипа.",
  "Internal error.": "Внутренняя ошибка.", "Write failed.": "Ошибка записи.",
  "Invalid upload.": "Неверные данные загрузки.", "Upload incomplete.": "Загрузка неполная.",
  "Upload interrupted.": "Загрузка прервана.", "Image verification failed.": "Ошибка проверки образа прошивки.",
  "Invalid app author.": "Неверный автор приложения.", "Source changed.": "Источник изменился.",
  "App changed.": "Приложение изменилось.", "App or source changed.": "Приложение или источник изменились.",
  "Automatic updates disabled.": "Автообновление отключено.",
  "Update requires manual installation.": "Обновление требует ручной установки.",
  "Applications unavailable.": "Приложения недоступны.",
  "Device name is too long (max {0}).": "Название устройства слишком длинное (максимум {0}).",
  "Device name is empty.": "Название устройства не задано.",
  "Device name has control characters.": "Название устройства содержит управляющие символы.",
  "Wi-Fi SSID is too long (max {0}).": "SSID Wi-Fi слишком длинный (максимум {0}).",
  "Wi-Fi SSID has control characters.": "SSID Wi-Fi содержит управляющие символы.",
  "Wi-Fi password is too long (max {0}).": "Пароль Wi-Fi слишком длинный (максимум {0}).",
  "Wi-Fi password must be printable ASCII.": "Пароль Wi-Fi должен содержать только печатные символы ASCII.",
  "Wi-Fi password without an SSID.": "Пароль Wi-Fi без SSID.",
  "Wi-Fi password must be at least 8 characters.": "Пароль Wi-Fi должен содержать не менее 8 символов.",
  "Wi-Fi off must be 0 or 1.": "Отключение Wi-Fi должно быть 0 или 1.",
  "NTP server is too long (max {0}).": "Адрес NTP-сервера слишком длинный (максимум {0}).",
  "NTP server is empty.": "NTP-сервер не задан.",
  "NTP server has invalid characters.": "Адрес NTP-сервера содержит недопустимые символы.",
  "Time zone must be a POSIX TZ string (max {0}).": "Часовой пояс должен быть строкой POSIX TZ (максимум {0}).",
  "Invalid city.": "Неверный город.",
  "Update interval must be {0}-{1} s.": "Интервал обновления должен быть {0}-{1} с.",
  "Button delay must be at most {0} ms.": "Задержка кнопок должна быть не более {0} мс.",
  "Full refresh must be {0}-{1}, or {2} for never.": "Полное обновление должно быть {0}-{1}, или {2} для отключения.",
  "Fast refresh must be 0 or 1.": "Быстрое обновление должно быть 0 или 1.",
  "Clock in header must be 0 or 1.": "Часы в заголовке должны быть 0 или 1.",
  "Unknown language.": "Неизвестный язык.", "Unknown font.": "Неизвестный шрифт.",
  "Dithering must be 0 or 1.": "Дизеринг должен быть 0 или 1.",
  "Automatic time must be 0 or 1.": "Автоматическое время должно быть 0 или 1.",
  "Logging must be 0 or 1.": "Журналирование должно быть 0 или 1.",
  "Unknown log level.": "Неизвестный уровень логирования.",
  "Automatic app updates must be 0 or 1.": "Автообновление приложений должно быть 0 или 1.",
  "Power saving must be 0, 1 or 2.": "Экономия батареи должна быть 0, 1 или 2.",
  "Invalid default app.": "Неверное приложение по умолчанию.",
  "Idle timeout must be {0}-{1} min.": "Время ожидания должно быть {0}-{1} мин.",
  "Keep-alive must be {0}-{1} h.": "Интервал принудительного обновления должен быть {0}-{1} ч.",
  /* Plain-text answers from screen and development routes. */
  "not found": "Не найдено", "no memory": "Недостаточно памяти",
  "the host did not answer": "Perinkpheral OS не ответила",
  "button=1..4 is missing": "Не задано button=1..4",
  "button is 1..4, press is short, long, down or up": "button: 1..4; press: short, long, down или up",
  "pressed": "Нажато", "opened": "Открыто", "stored": "Сохранено", "restarting": "Перезагрузка",
  "app=<name> is missing": "Не задано app=<name>",
  "no such application is installed": "Такое приложение не установлено",
  "name=<application>&file=<its file>": "name=<приложение>&file=<его файл>",
  "not a file's name": "Неверное имя файла",
  "the file is empty or too large for an application": "Файл пуст или слишком велик для приложения",
  "the device is busy": "Устройство занято",
  "not an application's name, or the storage refused": "Неверное имя приложения или ошибка хранилища",
  "the file could not be stored": "Не удалось сохранить файл",
  "app=<name> is missing or is not an application's name": "Не задано app=<name> или неверное имя приложения",
  "app=<name>&key=<key>, the value as the body": "app=<name>&key=<key>, значение в теле запроса",
  "the value is too long": "Значение слишком длинное", "the value did not arrive": "Значение не получено",
  "not stored": "Не сохранено",
  "Device unreachable.": "Устройство недоступно.", "Device busy.": "Устройство занято.",
  "Not confirmed.": "Не подтверждено.", "Not enough memory.": "Недостаточно памяти.",
  "Device busy. Retrying": "Устройство занято. Повторяем попытку",
  "Download interrupted. Retrying": "Загрузка прервалась. Повторяем попытку",
  "Device busy. Try again shortly.": "Устройство пока занято. Попробуйте чуть позже.",
  "Out of memory.": "Недостаточно памяти.", "Not enough storage.": "Недостаточно места.",
  "Storage error.": "Ошибка хранилища.", "Invalid request.": "Неверный запрос.",
  "Invalid order.": "Неверный порядок.",
  "Invalid companion address.": "Неверный адрес companion.", "Invalid certificate.": "Неверный сертификат.",
  "Invalid value.": "Неверное значение.", "Invalid value: {0}.": "Неверное значение: {0}.",
  "Invalid manifest.": "Неверный манифест.", "Invalid pack.": "Неверный пакет.",
  "Invalid catalog entry.": "Неверная запись каталога.", "Invalid source URL.": "Неверный адрес источника.",
  "Checksum mismatch.": "Контрольная сумма не совпадает.", "Download failed.": "Загрузка не удалась.",
  "Application ABIs": "ABI приложений",
  "Update the app.": "Обновите приложение.",
  "Incompatible firmware version.": "Несовместимая версия прошивки.",
  "Update Perinkpheral OS.": "Обновите Perinkpheral OS.", "App not found.": "Приложение не найдено.",
  "Not installed.": "Не установлено.", "No image.": "Нет образа.", "Forbidden.": "Запрещено.",
  "Source not found.": "Источник не найден.", "Too many sources.": "Слишком много источников.",
  "Source unavailable (HTTP {0}).": "Источник недоступен (HTTP {0}).",
  "Time is set automatically.": "Время устанавливается автоматически.",
  "Saved.": "Сохранено.", "Saved. Restarting.": "Сохранено. Перезагрузка.",
  "Saved. Restart to apply.": "Сохранено. Перезагрузите, чтобы применить.",
  "Installed.": "Установлено.", "Installed. Restarting.": "Установлено. Перезагрузка.",
  "Removed.": "Удалено.", "Restarting.": "Перезагрузка.", "Reset. Restarting.": "Сброшено. Перезагрузка.",
};

const LANGUAGES = { ru: RUSSIAN };
const LANGUAGE_KEPT = "perinkpheral-language";

/* The language the page was drawn in: the device's, as of the last time; a device that
 * reports another is shown again (setLanguage). */
const pageLanguage = (() => {
  try { return localStorage.getItem(LANGUAGE_KEPT) || "en"; } catch (error) { return "en"; }
})();
const words = LANGUAGES[pageLanguage] || {};

/* The patterns a whole text is matched against, longest first. Those with no word of three
 * letters ("{0} h", "{0} of {1}") are the scripts' own, through t(): matched against whatever
 * is on the page, they would take any text that ends in " h". */
const patterns = Object.keys(words).filter(text => text.includes("{0}") &&
                                                 /[A-Za-z]{3}/.test(text.replace(/\{\d\}/g, "")))
  .sort((a, b) => b.replace(/\{\d\}/g, "").length - a.replace(/\{\d\}/g, "").length)
  .map(text => [new RegExp("^" + text.replace(/[.*+?^$()|[\]\\]/g, "\\$&")
                                     .replace(/\{(\d)\}/g, "(?<p$1>.+?)") + "$"), words[text], text]);

/* Device responses that name a setting by its key: translated whatever the key. */
const ANSWERS_WITH_NAMES = new Set(["Invalid value: {0}."]);

const fill = (text, parts) => text.replace(/\{(\d)\}/g, (all, at) => parts[at] === undefined ? all : parts[at]);

/* A text in the page's language: a word of the list, or one built from a pattern and its parts. */
function t(text, ...parts) {
  return fill(words[text] || text, parts);
}

/* A whole text as shown, translated; null when it has no translation. */
function translated(text) {
  if (words[text]) return words[text];
  for (const [pattern, into, said] of patterns) {
    const found = text.match(pattern);
    /* A part with no digit is a user-given name ("Home min", "Every day"): the text is left as
     * is, and a text with a name is translated by the scripts through t(). The exception is the
     * device's responses, which name a setting by its key. */
    if (found && (ANSWERS_WITH_NAMES.has(said) ||
                  Object.values(found.groups).every(part => /\d/.test(part))))
      {return into.replace(/\{(\d)\}/g, (all, at) => found.groups["p" + at]);}
  }
  return null;
}

const SAID = ["title", "placeholder", "alt", "aria-label"];

function translate(node) {
  if (node.nodeType === Node.TEXT_NODE) {
    if (node.parentElement && node.parentElement.closest("[translate=no], script, style")) return;
    const text = node.nodeValue.trim(), into = text && translated(text);
    if (into && into !== text) node.nodeValue = node.nodeValue.replace(text, into);
    return;
  }
  if (node.nodeType !== Node.ELEMENT_NODE || node.closest("[translate=no]")) return;
  for (const name of SAID) {
    const value = node.getAttribute(name), into = value && translated(value);
    if (into && into !== value) node.setAttribute(name, into);
  }
  for (const child of node.childNodes) translate(child);
}

if (pageLanguage !== "en") {
  document.documentElement.lang = pageLanguage;
  translate(document.body);
  new MutationObserver(changes => {
    for (const change of changes) {
      if (change.type === "childList") change.addedNodes.forEach(translate);
      else translate(change.target);
    }
  }).observe(document.body, { childList: true, subtree: true, characterData: true,
                              attributes: true, attributeFilter: SAID });
}

/* The device's language, as its settings say: the page reloads in it when it changes. */
function setLanguage(language) {
  const wanted = LANGUAGES[language] ? language : "en";
  if (wanted === pageLanguage) return;
  try { localStorage.setItem(LANGUAGE_KEPT, wanted); } catch (error) { return; }
  location.reload();
}
