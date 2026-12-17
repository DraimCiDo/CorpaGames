const stateLabels = { up: 'Работает', down: 'Недоступен', unknown: 'Нет данных' };
const number = new Intl.NumberFormat('ru', { style: 'percent', maximumFractionDigits: 2 });
const dayLabel = new Intl.DateTimeFormat('ru', { day: 'numeric', month: 'long', timeZone: 'UTC' });
const timestamp = new Intl.DateTimeFormat('ru', { dateStyle: 'medium', timeStyle: 'short', timeZone: 'UTC' });
const percent = (value) => value === null ? '—' : number.format(value / 100);
const date = (value) => dayLabel.format(new Date(value));

function serviceCard(service) {
  const days = service.history.map((entry) => {
    const state = entry.down ? 'down' : entry.up ? 'up' : 'unknown';
    return `<span class="${state}" title="${date(entry.date)} · ${entry.uptime === null ? 'Нет данных' : percent(entry.uptime)}"></span>`;
  }).join('');
  const history = service.history.map((entry) =>
    `<li><time datetime="${entry.date}">${date(entry.date)}</time><span>${entry.uptime === null ? 'Нет данных' : percent(entry.uptime)}</span></li>`).join('');
  return `<article>
  <div class="summary"><div><h2>${service.name}</h2><p>${service.description}</p></div><span class="state ${service.state}">${stateLabels[service.state]}</span></div>
  <div class="bars" aria-hidden="true">${days}</div>
  <div class="range"><span>${date(service.history[0].date)}</span><strong>${percent(service.uptime)}<span class="range-label"> за 30 дней</span></strong><span>Сегодня</span></div>
  <details><summary>По дням · ${service.checks} проверок с результатом</summary><ul>${history}</ul></details>
</article>`;
}

export function renderPage(snapshot) {
  const state = snapshot.services.some((service) => service.state === 'down') ? 'down'
    : snapshot.services.every((service) => service.state === 'up') ? 'up' : 'unknown';
  const overall = {
    up: 'Все сервисы работают', down: 'Есть недоступные сервисы', unknown: 'Статус известен не для всех сервисов',
  }[state];
  const checkedAt = snapshot.checkedAt
    ? `Последняя проверка <time datetime="${snapshot.checkedAt}">${timestamp.format(new Date(snapshot.checkedAt))} UTC</time>`
    : 'Ожидаем первую проверку';
  return `<!doctype html>
<html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Статус сервисов · CorpaGames</title><link rel="stylesheet" href="/status/style.css"></head>
<body><header><nav aria-label="Главная навигация"><a href="/">CorpaGames</a><a href="/status">Обновить статус</a></nav></header>
<main><h1>Статус сервисов</h1>
<section class="overview ${state}" aria-label="Текущее состояние"><strong>${overall}</strong><p>${checkedAt}</p></section>
${snapshot.services.map(serviceCard).join('')}
<p class="footnote">Сервисы проверяются раз в минуту из сети сервера. Аптайм — доля успешных проверок за последние 30 календарных дней по UTC. Пропуски и проверки без результата не входят в расчёт.</p>
</main></body></html>`;
}
