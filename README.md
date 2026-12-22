<div align="center">

<img src="assets/openstation-avatar-256.png" alt="OpenStation Max" width="108" />

# OpenStation Max

**Открытая автономная прошивка, ИИ-ассистент и 4K ТВ-оболочка для Яндекс Станции Макс (`yandexstation_2`)**

[![Release](https://img.shields.io/github/v/release/Olegu621/OPENSTATION?label=OTA%20%D0%A0%D0%B5%D0%BB%D0%B8%D0%B7&color=6c5ce7&style=for-the-badge)](https://github.com/Olegu621/OPENSTATION/releases/latest)
[![Telegram Channel](https://img.shields.io/badge/Telegram_%D0%9A%D0%B0%D0%BD%D0%B0%D0%BB-@openstation__max-26A5E4?style=for-the-badge&logo=telegram&logoColor=white)](https://t.me/openstation_max)
[![Telegram Chat](https://img.shields.io/badge/Telegram_%D0%A7%D0%B0%D1%82-@YaStationHackNew-0088cc?style=for-the-badge&logo=telegram&logoColor=white)](https://t.me/YaStationHackNew)
[![Device](https://img.shields.io/badge/%D0%A0%D0%B5%D0%B2%D0%B8%D0%B7%D0%B8%D0%B8-0008_(TI)_%7C_00052_%7C_00053-00b894?style=for-the-badge)](#)

**Gemini Live · ChatGPT Realtime & Plus/Pro OAuth · Любой свой ИИ (OpenAI / Groq / OpenRouter / Ollama / DeepSeek) · Заводской 7-микрофонный Yandex VQE · Студийный DSP `f64` · Яндекс Музыка · SoundCloud · Spotify Connect · AirPlay 2 · Zigbee 3.0 · Home Assistant на колонке**

[Скачать релиз](https://github.com/Olegu621/OPENSTATION/releases/latest) · [Мобильный пульт (APK)](https://github.com/Olegu621/OPENSTATION/releases/download/v2.0.22/OpenStationMobile-1.0.0.apk) · [Установка с телефона (APK)](https://telegra.ph/Ustanovka-OpenStation-Max-2010-s-telefona-12-19) · [Telegram-канал](https://t.me/openstation_max) · [Telegram-чат](https://t.me/YaStationHackNew) · [Поддержать проект (Донат)](#-сообщество-и-поддержка-проекта)

<br/>

<img src="docs/images/08_web_remote_leds.png" alt="OpenStation Max — Главная веб-панель управления" width="94%" />

</div>

---

## 💬 Сообщество и поддержка проекта

<table>
  <tr>
    <td width="50%" valign="top">
      <h3>📢 Telegram-ресурсы проекта</h3>
      <ul>
        <li><b>Официальный канал (новости, релизы, гайды):</b><br/><a href="https://t.me/openstation_max"><b>https://t.me/openstation_max</b></a> (<code>@openstation_max</code>)</li>
        <li><b>Чат сообщества (помощь, обсуждение, плагины):</b><br/><a href="https://t.me/YaStationHackNew"><b>https://t.me/YaStationHackNew</b></a> (<code>@YaStationHackNew</code>)</li>
        <li><b>Баг-репорты и предложения:</b><br/><a href="https://github.com/Olegu621/OPENSTATION/issues">GitHub Issues</a></li>
      </ul>
    </td>
    <td width="50%" valign="top">
      <h3>❤️ Поддержать разработку (Донат)</h3>
      <p>Проект развивается открыто и бесплатно. Если вам нравится прошивка, поддержать автора можно переводом на карту <b>Т-Банк (Тинькофф)</b>:</p>
      <pre><code>2200 3961 2394 9584</code></pre>
      <p><a href="https://t.tb.ru/pm_short/57J4piiwt3D">🔗 Быстрая ссылка для перевода в Т-Банк</a></p>
    </td>
  </tr>
</table>

> **Независимый проект.** OpenStation Max создан для владельцев устройств, желающих свободно выбирать голосового помощника, приложения и оболочку ТВ. Название модели указывает исключительно на аппаратную совместимость. Проект не связан с компанией Яндекс и не представляет её интересы. Перед установкой ознакомьтесь с разделом [Перед установкой](#перед-установкой).

---

## ✨ Главные возможности (`v2.0.22`)

### 🤖 Любой ИИ-ассистент и живой голосовой диалог
- **Gemini Live (прямой голосовой поток):** мгновенный отклик с предпрогревом WebSocket, 30 живых голосов, компьютерное зрение экрана ТВ (`look_at_screen` — ассистент видит, что открыто на телевизоре), режим шёпота и встроенный автовыбор **Smart DNS (`smart-auto`)** без сторонних прокси.
- **ChatGPT (OpenAI Realtime и подписка Plus/Pro по OAuth):** поддержка нативного потокового голоса OpenAI Realtime (`gpt-realtime-1.5`, `gpt-live-1.1-codex`, голоса `marin`, `cedar` и др.) и актуальных моделей Codex (`gpt-6.2-sol`, `gpt-6.3-astra`, `gpt-6-luna` с автообновлением каталога) как по API-ключу, так и через вход по подписке **ChatGPT Plus / Pro (OAuth)** без API-ключа.
- **Настройка любого своего ИИ-провайдера вручную:** готовые пресеты **OpenAI**, **OpenRouter**, **Groq**, **Google Gemini**, **DeepSeek**, **GLM (Z.ai)**, **Qwen**, **Ollama**, **LM Studio**, **Своё**, сохранение собственных пресетов (`+`), редактируемый **Адрес API** (`cloudBaseUrl`), кнопка **«Список»** (автозагрузка моделей с `/models`) и раздельное хранение ключей на колонке для каждого провайдера (включая авто-распознавание голоса `Whisper` / `DeepSeek ASR`).
- **Живые персонажи (`live-personas`):** переключение и создание своих ИИ-персонажей с индивидуальным голосом, характером, памятью диалогов, эмоциями на переднем экране `25×16` и цветом LED-кольца.

### 🎙 Микрофоны, отклик на «Алису» и студийный звук `IEEE-754 f64`
- **Заводской режим `Заводская Yandex VQE` (`stock_vqe`):** задействует все **7 PDM-микрофонов**, аппаратную обратную связь динамиков и штатный двухканальный споттер, обеспечивая чёткий отклик на *«Алиса»* спокойным голосом даже поверх громкой музыки. Также поддерживаются `AAudio VQE + WebRTC AEC3/NS2` и `sherpa-onnx` для любого кастомного имени активации (*«Джарвис»*, *«Пятница»*, *«Макс»* и др.).
- **Быстрые команды без имени:** *«тише»*, *«громче»* (с настраиваемым шагом громкости), *«пауза»*, *«стоп»*, *«дальше»*, *«хватит»* работают локально во время музыки и звонка будильника/таймера.
- **Студийный 64-битный DSP-тракт (`Студийный звук f64`):** выделение голоса *Clarity Vx Pro `f64`*, компрессор *Pro-C 2 `f64`* (6 стилей), кирпичный True-Peak лимитер *Pro-L 2 `f64`* и высокоточная **6-полосная калибровка акустики комнаты** прямо в аппаратные биквады усилителей.
- **Поддержка всех ревизий железа и эквалайзер:** полная поддержка плат **`0008` (`TI TAS5825M` + `PCM1774`)**, **`00052`** и **`00053` (`SY6045S` + `ES8156`)**, 10-полосный графический эквалайзер на ТВ и смартфонах, тонкий баланс НЧ/ВЧ, HDMI AudioPolicy с ТВ-кривой громкости и одновременный вывод звука **«Вместе» (Колонка + HDMI)**.

### 🎵 Музыка, видео голосом и 4K ТВ-лаунчер
- **Все музыкальные сервисы в одном месте:** нативная **Яндекс Музыка** (Моя волна, поиск, коллекция, вход по QR), **SoundCloud** (тренды, поиск, OAuth-вход и плейлисты), **Spotify + Spotify Connect**, **Интернет-радио**, **OpenStation Connect** (передача звука с ПК по сети), **AirPlay 2**, режим **Bluetooth-колонки (A2DP Sink)** и плагины (*Music Assistant*).
- **Прямое включение видео голосом (`play_video`):** фразы вроде *«Алиса, включи видео про космос»* или *«включи на ютубе…»* автоматически находят нужный ролик, будят ТВ по HDMI-CEC и сразу запускают полноэкранное воспроизведение в **SmartTube** или **YouTube TV**.
- **Обновлённый 4K ТВ-лаунчер:** 3 экрана (*«Сфера» ↔ «Музыка и ТВ» ↔ «Станция»*), единый мини-плеер на левом экране (отображает и переключает активный Spotify, Яндекс Музыку, SoundCloud или сторонний плеер), заставка **живого камина в 4K 60fps** и встроенный **Маркет ТВ-приложений** (*SmartTube, RuStore TV, Happ TV, Кинопоиск, VK Видео, CloudStream, TorrServe, Nova Player* и др., плюс загрузка любых APK через веб-панель).

### 🏠 Умный дом, матрица `25×16` и модульные плагины
- **Умный дом без внешних серверов:** встроенный **Zigbee 3.0 хаб** (лампы RGB/CCT, розетки, термостаты, датчики климата/протечки/открытия), установка полноценного **Home Assistant прямо на саму колонку (`:8123`)** в один клик или подключение к внешнему серверу HA, **Wyoming Satellite (`:10700`)**, **MQTT Auto-Discovery** и запуск сценариев голосом (*«Спокойной ночи»*, *«Я дома»*, *«Кино»*).
- **Экран-матрица `25×16` (`fb5`) и 24 RGB LED-кольцо (`fb4`):** плавная ручная и авто-яркость (в процентах), редактор пиксельных лиц и иконок задач, анимация снега, синхронное следование кольца за колесом громкости и встроенный плагин **«Громкость 1–10»** со штатной дробной прокруткой цифр.
- **Мобильное приложение `OpenStation Mobile 1.0.0` (Android APK):** само находит станцию и подключается по **Bluetooth (BLE GATT + RFCOMM)** без ввода IP и без PIN-кода — работает **даже сразу после прошивки станции без настроенного Wi-Fi**! Включает все разделы веб-панели, медиа-плеер в шторке Android и встроенную **настройку Wi-Fi сетей 2.4 / 5 ГГц** со смартфона по Bluetooth ([скачать `OpenStationMobile-1.0.0.apk`](https://github.com/Olegu621/OPENSTATION/releases/download/v2.0.22/OpenStationMobile-1.0.0.apk)).
- **Веб-пульт `http://<IP>:8080` (`http://station-max.local:8080`):** мгновенный поиск по всем настройкам, сенсорная крестовина и тачпад для ТВ, выборочный сброс настроек по категориям, бэкап конфигурации и обновления **OTA в один клик**.

---

## 📸 Галерея интерфейса (`v2.0.22`)

### Веб-панель управления (`http://station-max.local:8080`)

<table>
  <tr>
    <td width="50%" align="center"><img src="docs/images/09_web_remote_alice.png" alt="Алиса и живой диалог" /><br/><sub><b>Алиса:</b> живой диалог, выбор голоса, имени и чувствительности микрофонов</sub></td>
    <td width="50%" align="center"><img src="docs/images/09b_web_custom_ai.png" alt="Настройка любого ИИ-провайдера" /><br/><sub><b>Свой ИИ-ассистент:</b> пресеты OpenAI / Groq / OpenRouter / Gemini / Ollama, адрес API и список моделей</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/images/11_web_remote_audio_dsp.png" alt="Звук и подсветка" /><br/><sub><b>Звук и подсветка:</b> маршруты вывода, 10-полосный EQ, LED-кольцо и экран 25×16</sub></td>
    <td width="50%" align="center"><img src="docs/images/12_web_remote_mics.png" alt="Плагины и Студийный звук f64" /><br/><sub><b>Плагины:</b> Студийный звук f64 (Clarity Vx / Pro-C 2 / Pro-L 2), Живые персонажи и Громкость 1–10</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/images/10_web_remote_music_tv.png" alt="Музыка и таймеры" /><br/><sub><b>Музыка и таймеры:</b> Моя волна, Spotify, SoundCloud, Радио и музыкальные будильники</sub></td>
    <td width="50%" align="center"><img src="docs/images/13_web_remote_smart_home.png" alt="Умный дом и Zigbee 3.0" /><br/><sub><b>Умный дом:</b> голосовые сценарии, автоматизации, датчики, Zigbee 3.0 и Home Assistant на колонке</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/images/16_web_remote_system.png" alt="Система, OTA и сброс" /><br/><sub><b>Система:</b> OTA-обновления v2.0.21, Smart DNS, бэкап, часовой пояс и выборочный сброс настроек</sub></td>
    <td width="50%" align="center">
      <img src="docs/images/14_web_remote_mobile_leds.png" alt="Мобильная веб-панель: Звук" width="47%" />
      <img src="docs/images/15_web_remote_mobile_pad.png" alt="Мобильная веб-панель: Пульт" width="47%" /><br/>
      <sub><b>На смартфоне:</b> адаптивное меню, эквалайзер, мини-плеер и сенсорный ТВ-пульт / тачпад</sub>
    </td>
  </tr>
</table>

### ТВ-лаунчер 4K (`OpenStationLauncher`)

<table>
  <tr>
    <td width="50%" align="center"><img src="docs/images/01_home_orb_ready.png" alt="Главный экран Сфера" /><br/><sub><b>Экран «Сфера»:</b> голосовая сфера, часы и быстрый доступ</sub></td>
    <td width="50%" align="center"><img src="docs/images/04_screen_media_dock.png" alt="Экран Музыка и ТВ" /><br/><sub><b>Экран «Музыка и ТВ»:</b> плеер и каталог установленных ТВ-приложений</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/images/05_screen_station_settings.png" alt="Экран Станция" /><br/><sub><b>Экран «Станция»:</b> QR-код веб-панели, быстрые переключатели, звук и OTA</sub></td>
    <td width="50%" align="center"><img src="docs/images/06_yandex_music_player.png" alt="Плеер музыки" /><br/><sub><b>ТВ-плеер:</b> Яндекс Музыка, Моя волна, SoundCloud и обложки в 4K</sub></td>
  </tr>
</table>

---

## 🚀 Установка

### Вариант 1 — С телефона без ПК и разборки (APK-установщик)

Самый простой способ для станций, где можно установить APK:

1. Откройте подробную пошаговую инструкцию со скриншотами: **[📖 Инструкция по установке OpenStation Max с телефона (Telegra.ph)](https://telegra.ph/Ustanovka-OpenStation-Max-2010-s-telefona-12-19)**.
2. Скачайте APK-установщик **[`OpenStationInstaller-2.0.10.apk`](https://github.com/Olegu621/OPENSTATION/releases/download/v2.0.10/OpenStationInstaller-2.0.10.apk)** и запустите установку по инструкции.
3. После первого запуска установите на смартфон **[`OpenStationMobile-1.0.0.apk`](https://github.com/Olegu621/OPENSTATION/releases/download/v2.0.22/OpenStationMobile-1.0.0.apk)** (приложение само подключится к станции по Bluetooth и поможет настроить Wi-Fi!) либо откройте **Веб-пульт (`:8080`) → Система → Проверить обновления**, чтобы в один клик обновиться по воздуху до актуальной версии **`v2.0.22`**.

### Вариант 2 — С компьютера по root ADB (`FLASH_OPENSTATION.bat`)

Для станций с уже открытым root ADB по USB или Wi-Fi:

1. Скачайте репозиторий и запустите [`FLASH_OPENSTATION.bat`](FLASH_OPENSTATION.bat) (скрипт сам скачает `adb` при необходимости).
2. Выберите `[1]` (USB ADB) или `[2]` (Wi-Fi `IP:5555`). Скрипт проверит SHA-256 по `firmware/manifest.json`, сохранит резервную копию конфигов в `backup/`, установит `openstationd`, лаунчер и ТВ-клавиатуру и перезагрузит колонку.
3. Пройдите Мастер первичной настройки на экране ТВ или с телефона по QR-коду (`http://<IP>:8080/#wizard`): выберите часовой пояс, подключите ИИ-ассистента (Gemini, ChatGPT OAuth или свой API) и музыкальные сервисы.

### Вариант 3 — Через сервисный USB-порт (`OpenStationFlasher.exe` / Unbrick)

Для чистой прошивки разделов (`boot`, `dtbo`, `odm`, `product`, `vbmeta`, `vendor`, `system`) через 7-пиновый сервисный разъём под резиновой заглушкой (`1B8E:C003`, при разблокированном USB Boot):

1. Запустите **`OpenStationFlasher.exe`** от имени администратора *(или [`FLASH_GUI.bat`](FLASH_GUI.bat))*.
2. Замкните пин `6` (`BOOT`) на `3` (`GND`) на сервисном разъёме (`+5V` USB не подключать, USB Burning Tool закрыть):
   ```text
   [AUX]   1     2     3     4     5     6     7
           DATA+ DATA- GND   ─     ─     BOOT  ─
                       └─────────────────┘ замкнуть 6 на 3 (GND), +5V USB НЕ подключать
   ```
3. Нажмите **«Проверить подключение и установить»** — установщик проверит драйвер WorldCup, скачает актуальный ROM с проверкой SHA-256 и запишет разделы. Подробности и диагностика блокировки BootROM описаны в [docs/INSTALLER.md](docs/INSTALLER.md).

### 🔄 Обновления по воздуху (OTA) и откат

- **OTA без ПК:** все последующие обновления (`openstationd`, `bootlogod`, `OpenStationLauncher.apk`, `OpenStationIME.apk`, `bootanimation.zip`, `logo.img`) проверяются по SHA-256 и ставятся прямо из веб-панели или с экрана ТВ с автоматической защитой и откатом при сбое старта.
- **Выборочный сброс:** в разделе **Система → Сброс настроек** можно сбросить любую отдельную категорию (*Ассистент*, *Звук*, *Подсветка*, *Музыка*, *Умный дом*, *Плагины*, *Сеть*), сохранив API-ключи.
- **Откат ADB-установки:** скрипт [`ROLLBACK_STOCK.bat`](ROLLBACK_STOCK.bat) возвращает сохранённые в `backup/` файлы штатной оболочки.

---

## ⚠️ Перед установкой

- **Право собственности и риски:** убедитесь, что устройство принадлежит вам и вы вправе модифицировать его ПО (для станций по подписке сохраняются условия договора). Сохраните резервные копии важных данных: модификация системных разделов выполняется на ваш страх и риск и может привести к потере гарантии или невозможности возврата на заводской образ без полного дампа eMMC.
- **Локальная сеть и ключи API:** веб-панель работает в локальной сети на порту `:8080` — используйте её только в доверенной домашней Wi-Fi сети и не пробрасывайте порт `8080` в интернет. API-ключи хранятся локально на колонке и скрыты из публичного `/api/status`.
- **Сторонние компоненты и авторы:** список используемых библиотек с открытым кодом приведён в [THIRD_PARTY.md](THIRD_PARTY.md). Правила участия в разработке и адаптации под другие Android TV устройства — в [CONTRIBUTING.md](CONTRIBUTING.md).

---

## 🛠 Сборка из исходников и структура проекта

<details>
<summary><b>Команды сборки и дерево директорий</b></summary>

### Сборка пакета прошивки (`firmware/`)
Требуются: **JDK 17**, **Android SDK (`android-34`)**, **Android NDK `26.3.11579264`**, **CMake 3.22+**, **Ninja**, **Python 3**, **Node.js 18+**.

```powershell
# Полная сборка openstationd, bootlogod, OpenStationLauncher.apk и firmware/manifest.json
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build_firmware.ps1

# Запуск JS-тестов веб-панели и локального Home Assistant
node --test daemon/tests/web_controls_test.js daemon/tests/local_ha_test.js
```

### Структура репозитория
```text
├── OpenStationFlasher.exe / FLASH_GUI.bat   # GUI-установщик для Windows (сервисный USB / ADB)
├── FLASH_OPENSTATION.bat                    # Скрипт установки по root ADB (USB / Wi-Fi)
├── FLASH_SERVICE_PORT.bat                   # Консольный USB-флешер
├── ROLLBACK_STOCK.bat                       # Откат ADB-установки из backup/
├── daemon/                                  # C++17 системный демон openstationd + bootlogod + Web UI (:8080)
├── launcher/                                # Android TV 4K лаунчер OpenStationLauncher + Маркет + плееры
├── mobile/                                  # Мобильное Android-приложение OpenStation Companion
├── ime/                                     # Экранная ТВ-клавиатура OpenStationIME с голосовой диктовкой
├── plugins/                                 # Встроенные и внешние плагины (DSP f64, персонажи, Music Assistant)
├── service_flash/ & src_flasher/            # Движок прошивки Amlogic USB и исходники C# WPF установщика
├── firmware/ & rom/                         # Готовые релизные бинарники, APK и SHA-256 манифесты
├── assets/                                  # Модели sherpa-onnx / Silero VAD, сертификаты, графика
├── scripts/                                 # Скрипты сборки, деплоя и упаковки релизов
└── docs/                                    # Документация и актуальные скриншоты интерфейса
```

</details>

---

<div align="center">

**Канал проекта:** [t.me/openstation_max](https://t.me/openstation_max) · **Чат:** [@YaStationHackNew](https://t.me/YaStationHackNew) · **Донат (Т-Банк):** `2200 3961 2394 9584`

</div>
