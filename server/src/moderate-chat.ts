import { listChatReports, readChatReport, resolveChatReport } from './chat-moderation.js';
import { listProfileReports, readProfileReport, resolveProfileReport } from './profile-reports.js';
import { createPool } from './database.js';

const [command, id, operator, days, ...rest] = process.argv.slice(2);
const profiles = command?.endsWith('-profile');
const action = profiles ? command.slice(0, -8) : command;
const identifier = profiles ? /^[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}$/i : /^[1-9][0-9]{0,17}$/;
const validId = identifier.test(id ?? '');
const validOperator = operator?.trim() && operator.trim().length <= 100 && !/\p{Cc}/u.test(operator);
const validDays = /^(?:[1-9]|[12][0-9]|30)$/.test(days ?? '');
const listing = action === 'list' && id === undefined;
const inspection = action === 'show' && validId && operator === undefined;
const dismissal = action === 'dismiss' && validId && validOperator && days === undefined;
const suspension = action === 'suspend' && validId && validOperator && validDays && rest.length === 0;
if (!listing && !inspection && !dismissal && !suspension) {
  console.error('Usage: moderate-chat list | show <id> | dismiss <id> <operator> | suspend <id> <operator> <days:1-30>');
  console.error('Append -profile to a command to review profile reports by UUID.');
  process.exitCode = 2;
} else {
  const pool = createPool(process.env.DATABASE_URL);
  const list = profiles ? listProfileReports : listChatReports;
  const read = profiles ? readProfileReport : readChatReport;
  const resolve = profiles ? resolveProfileReport : resolveChatReport;
  try {
    const result = listing ? await list(pool) : inspection ? await read(pool, id)
      : await resolve(pool, id, operator.trim(), suspension ? Number(days) : undefined);
    if (result) console.log(JSON.stringify(result, null, 2));
    else {
      console.error(inspection ? 'Report not found.' : 'No pending report for this ID.');
      process.exitCode = 1;
    }
  } catch {
    console.error('Moderation operation failed.');
    process.exitCode = 1;
  } finally {
    await pool.end();
  }
}
