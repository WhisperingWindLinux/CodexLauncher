# CodexLauncher

ТЗ №1 · консольный прототип исследования профилей официального Codex Desktop на macOS arm64. На проверенном Mac Codex и ChatGPT находятся в одном `/Applications/ChatGPT.app` с идентификатором `com.openai.codex`.

## Сборка и проверки

Требуются Qt 6.11, CMake ≥ 3.24 и Apple Clang из Xcode. Для установки Qt в другом каталоге укажите её префикс.

```sh
cmake -S . -B build/tz01 -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.1/macos" \
  -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build/tz01 --parallel 8
ctest --test-dir build/tz01 --output-on-failure
```

CTest использует временные каталоги и тестовый bundle без окон. Для его проверки LaunchServices нужна обычная графическая сессия macOS с доступом к системному сервису. Официальное приложение в CTest не используется.

```sh
PROBE=./build/tz01/codex-launch-probe
"$PROBE" inspect
"$PROBE" status --app /Applications/ChatGPT.app
"$PROBE" launch --profile main --dry-run --app /Applications/ChatGPT.app
```

`--app` выбирает подписанную установку при неоднозначном discovery. `status` возвращает 3 при работающем GUI, подозрении на другие Codex-процессы или неполной инвентаризации. Dry-run проверяет bundle и строит план без запуска, Quit и создания lock.

## Ручная проверка

Войдите в отдельного тестового пользователя macOS без реальных данных Codex и ChatGPT. Выполняйте команды из терминала этой графической сессии. Сначала завершайте незаконченные задачи и проверяйте `status`.

```sh
"$PROBE" prepare
read -r RUN
read -r A
read -r B
"$PROBE" launch --run "$RUN" --profile "$A" --dry-run
"$PROBE" launch --run "$RUN" --profile "$A" --confirm-disposable-account
```

В три строки для `read` введите UUID после меток `Run`, `A`, `B` из вывода `prepare`. После первого запуска без входа проверьте видимый аккаунт и фактические записи в оба хранилища. Контрольные варианты `--variant standard`, `home-only` и `home-and-gui` проводите без входа, каждый в чистом тестовом окружении. Они могут писать в его стандартные каталоги. Подробный порядок и команды наблюдения приведены в [контракте запуска](docs/research/tz-01-launch-contract.md#ручная-проверка).

После подтверждения путей выполните ручной вход в два разрешённых аккаунта через официальный интерфейс. Проверьте A и B по отдельности, выполните B → A → B → A → B и перезагрузку. При переключении можно штатно выйти по Cmd+Q или добавить к команде `--confirm-quit` после проверки незавершённых задач. Проверьте аккаунт и workspace, синтетический чат, настройку и отсутствие данных другого профиля на каждом шаге.

Код 10 означает `ProcessStartedProfileUnverified`. При 3, 4 или 5 прочитайте сообщение и выполните `status`. При таймауте LaunchServices дождитесь разрешения состояния и проверьте открытые окна, процессы и пути до любой новой попытки. При появлении чужого аккаунта, смешивании данных или записи в неожиданный каталог остановите эксперимент до повторного входа.

Проверку основного профиля выполняет владелец только после успешной изоляции A/B, явного согласия и самостоятельной проверки актуального защищённого бэкапа.

```sh
"$PROBE" launch --profile main --confirm-main --app /Applications/ChatGPT.app
```

Удаление тестовых данных и выход из аккаунта описаны в [контракте запуска](docs/research/tz-01-launch-contract.md#завершение-эксперимента).

## Документы

- [Правила разработки](AGENTS.md) и [архитектура](ARCHITECTURE.md)
- [Продуктовые решения](docs/product-decisions.md)
- [Исследование и карта данных](docs/research/tz-01-findings.md)
- [Матрица T01–T25](docs/research/tz-01-test-matrix.md)
