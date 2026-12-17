# Mindustry 160.8: два настоящих клиента

Опциональная проверка игрового движка на одном Linux-хосте. Нужны Java 21,
Xvfb с OpenGL/GLX и официальные `Mindustry.jar` и `server-release.jar` версии
[160.8](https://github.com/Anuken/Mindustry/releases/tag/v160.8).
Контрольные суммы и результат облачного прогона сохранены в
[отчёте](../../../docs/verification/mindustry-160.8-linux.json).

В отдельных временных каталогах сервера и двух клиентов создайте мод
`mods/corpa-qa` с `scripts/main.js`, скопированным из `probe.js`, и `mod.json`:

```json
{"name":"corpa-qa","version":"1.0","minGameVersion":"160"}
```

На сервере каталог модов находится в `config/mods`. Мод должен присутствовать
на всех трёх экземплярах: обычная проверка совместимости Mindustry остаётся включённой.
Скрипт на сервере ничего не выполняет; клиентам он задаёт ввод и собирает телеметрию.
Он отправляет обычные игровые запросы в очередь строительства игрока.

Запустите сервер из его отдельного рабочего каталога, затем введите команды:

```text
java -Xmx512m -jar /absolute/path/server-release.jar
config port 16567
host Glacier sandbox
```

Запустите `Xvfb :91 -screen 0 1280x720x24 -nolisten tcp`. В двух других терминалах
запустите клиенты с разными каталогами данных. Для второго замените роль `A`
на `B`, каталог `client-A` на `client-B` и имя журнала.

```bash
DISPLAY=:91 LIBGL_ALWAYS_SOFTWARE=1 java -Xmx768m \
  -Dmindustry.data.dir=/absolute/path/client-A \
  -Dcorpagames.qa.role=A \
  -jar /absolute/path/Mindustry.jar \
  -gl 3.3 -width 640 -height 600 -maximized false > client-A.log 2>&1
```

Клиенты подключаются к `127.0.0.1:16567`. Первый строит стену около ядра,
второй удаляет её. Оба должны увидеть двух игроков, появление и удаление стены.
Проверка журналов:

```bash
python tests/games/mindustry/assert_probe.py client-A.log client-B.log
```

Это проверяет настоящую общую сессию и обмен состоянием. На облачном стенде
также пройден запуск обеих копий из двух собранных CorpaGames после входа,
приглашения и проверки файлов. Подготовка аккаунтов, дружбы, комнаты и реестра
выполнена через API; внутри игры ввод автоматизирует этот QA-мод.
Дистрибутивы FreeTP/Igruha, другая ОС, другой компьютер и выход через интернет
проходят отдельную приёмку по [MULTIPLAYER.md](../../../docs/MULTIPLAYER.md).
