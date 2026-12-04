# Развёртывание CorpaGames на своём сервере

Сайт и лаунчер используют один API и одну базу аккаунтов. По адресу `https://games.example.com` открывается сайт, а лаунчер обращается к `/v1/` на том же домене. Адрес открытого профиля имеет вид `https://games.example.com/u/<profile_id>`. Замените `games.example.com` на свой домен во всех примерах.

## Первый запуск

1. Установите Git, OpenSSL, Docker Engine и Docker Compose v2 на Linux-сервер. Проверьте, что `docker compose version` работает от пользователя, который будет запускать сервисы. [Инструкция по установке Docker на Ubuntu](https://docs.docker.com/engine/install/ubuntu/)
2. Создайте DNS-запись `A` с адресом сервера. Добавляйте `AAAA`, если сервер принимает входящие подключения по IPv6. Откройте TCP-порты 80 и 443 в firewall сервера и у хостинг-провайдера. Они должны быть свободны для Caddy. Caddy получает и продлевает TLS-сертификат автоматически. API, сайт и PostgreSQL доступны Caddy внутри сети Docker.
3. Скачайте проект и создайте файл настроек. Команда берёт ветку PR, пока изменения в ней. После слияния используйте основную ветку проекта.

   ```bash
   git clone --branch docs/corpagames-platform-roadmap https://github.com/DraimCiDo/CorpaGames.git
   cd CorpaGames/deploy
   umask 077
   cp -n .env.example .env
   chmod 600 .env
   openssl rand -hex 32
   ```

4. Откройте `.env` в редакторе и заполните оба значения. Для пароля используйте сгенерированные 64 шестнадцатеричных символа. Храните `.env` отдельно от резервной копии и Git.

   ```dotenv
   CORPAGAMES_DOMAIN=games.example.com
   POSTGRES_PASSWORD=
   ```

5. Из каталога `deploy` проверьте настройки, соберите образы и запустите стек.

   ```bash
   docker compose config --quiet
   docker compose build api web status
   docker compose up -d
   docker compose ps --all
   docker compose logs migrate
   curl --fail --show-error https://games.example.com/health/ready
   ```

   Сервис `migrate` должен завершиться с кодом 0. `/health/ready` должен вернуть `{"status":"ready"}`. Если HTTPS ещё не поднялся, проверьте DNS, порты и журнал `docker compose logs --tail=100 caddy`. Для диагностики остальных сервисов выполните `docker compose logs --tail=100 api web postgres`.

## Страница статуса

Публичная страница доступна по адресу `https://games.example.com/status`. Проверить ответ можно командой `curl --fail https://games.example.com/status/data.json`. Отдельный контейнер `status` раз в минуту проверяет из сети Docker главную страницу сайта, ответ API и подключение API к PostgreSQL. Когда API недоступен, состояние PostgreSQL отображается как «Нет данных».

Страница и история работают при остановке сайта или API, пока доступны сервер, Caddy и контейнер `status`. При отключении сервера или Caddy внешняя проверка с другого хоста нужна для наблюдения за доменом. Встроенный аптайм отражает измерения из Docker, поэтому сбои DNS, TLS или доступа из интернета могут остаться за пределами этих измерений.

История начинается с первой проверки. Аптайм рассчитан по успешным и неуспешным измерениям за последние 30 календарных дней по UTC. Пропущенные измерения и неопределённое состояние базы исключаются. SQLite хранится на томе `status-data` и переживает обновление контейнера. Резервная копия PostgreSQL хранит данные приложения, а для истории мониторинга используйте отдельную резервную копию тома.

## Подключение лаунчера

Для распространяемых сборок задайте адрес сервера при конфигурации CMake. Используйте тот же домен, который указан в `deploy/.env`.

```bash
cmake -S . -B build -DCORPAGAMES_DEFAULT_API_URL=https://games.example.com
cmake --build build --config Release
```

Qt и остальные зависимости устанавливаются по инструкции сборки проекта. После пересборки адрес будет встроен в пакет. Для сборок GitHub Actions задайте переменную репозитория `CORPAGAMES_DEFAULT_API_URL` в Settings → Secrets and variables → Actions → Variables. Её читают сборки Windows Setup и Linux AppImage. Для существующей сборки с поддержкой серверного аккаунта можно переопределить адрес на время запуска.

На Linux или Steam Deck запустите AppImage из терминала или задайте переменную в параметрах запуска.

```bash
CORPAGAMES_API_URL=https://games.example.com ./CorpaGames.AppImage
```

На Windows выполните из каталога, где находится исполняемый файл лаунчера.

```powershell
$env:CORPAGAMES_API_URL = 'https://games.example.com'
.\arachnel_app.exe
```

Откройте сайт и создайте тестовый аккаунт. Войдите с той же почтой и паролем в настройках аккаунта лаунчера. Профиль должен иметь тот же UUID, а кнопка «Открыть на сайте» вести на его страницу. Проверьте ссылку в приватном окне. После скрытия профиля анонимный переход на прежнюю ссылку должен вернуть 404.

Вход, регистрация, чтение профиля и изменение его видимости требуют доступного сервера. Локальная библиотека и запуск установленных игр продолжают работать при отключении сервера. Отправка накопленных событий загрузки возобновляется после подключения с действующей сессией.

### Игровое время

Лаунчер показывает время на карточке игры и хранит интервалы в локальной SQLite.
В личном кабинете сайта видны суммарное время аккаунта и разбивка по играм.
Для синхронизации войдите в аккаунт в лаунчере и запустите игру, которая сопоставлена
с каталогом вашего сервера. Если связь пропадёт после входа, очередь сохранится
и отправится при восстановлении соединения. Сеансы без входа учитываются на устройстве.

В разделе «Данные открытого профиля» личного кабинета можно отдельно включить показ
общего времени и статуса лаунчера с текущей игрой. Оба поля по умолчанию скрыты.
Лаунчер обновляет статус раз в 30 секунд. При потере связи сервер перестаёт
показывать сессию онлайн через 90 секунд после последнего сигнала.


## Резервное копирование

Запускайте команды из `deploy`. Перед обновлением сделайте архив базы. Храните копию архива на другом носителе или сервере с ограниченным доступом.

```bash
umask 077
backup="corpagames-$(date -u +%Y%m%dT%H%M%SZ).dump"
docker compose exec -T postgres pg_dump -U corpagames -d corpagames -Fc > "$backup"
docker compose exec -T postgres pg_restore --list < "$backup"
```

Проверьте восстановление в отдельную базу с новым именем. Команды сохраняют рабочую базу `corpagames` и её подключение в API.

```bash
docker compose exec -T postgres createdb -U corpagames corpagames_restore_check
docker compose exec -T postgres pg_restore --exit-on-error -U corpagames -d corpagames_restore_check < "$backup"
docker compose exec -T postgres psql -U corpagames -d corpagames_restore_check -c '\dt'
```

## Обновление

После резервного копирования обновите исходники через `git pull --ff-only`. Для миграции запланируйте перерыв в работе сайта и API.

```bash
docker compose build api web status
docker compose stop caddy web api
docker compose up -d --force-recreate web status caddy
docker compose ps --all
docker compose logs migrate
curl --fail --show-error https://games.example.com/health/ready
```

При изменении образа Compose обновляет контейнер миграций и ждёт её завершения до запуска API. Если миграция завершилась с ошибкой, проверьте её журнал и устраните причину перед повторным запуском. Docker-том `postgres` хранит аккаунты и данные платформы, а `caddy-data` хранит сертификаты. Для остановки используйте `docker compose stop`.
