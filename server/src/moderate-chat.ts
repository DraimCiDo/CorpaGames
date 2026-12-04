import { listChatReports, readChatReport, resolveChatReport } from './chat-moderation.js';
import { createPool } from './database.js';

const [command, messageId, operator, days, ...rest] = process.argv.slice(2);
const validId = /^[1-9][0-9]{0,17}$/.test(messageId ?? '');
const validOperator = operator?.trim() && operator.trim().length <= 100 && !/\p{Cc}/u.test(operator);
const validDays = /^(?:[1-9]|[12][0-9]|30)$/.test(days ?? '');
const listing = command === 'list' && messageId === undefined;
const inspection = command === 'show' && validId && operator === undefined;
const dismissal = command === 'dismiss' && validId && validOperator && days === undefined;
const suspension = command === 'suspend' && validId && validOperator && validDays && rest.length === 0;
if (!listing && !inspection && !dismissal && !suspension) {
  console.error('Usage: moderate-chat list | show <messageId> | dismiss <messageId> <operator> | suspend <messageId> <operator> <days:1-30>');
  process.exitCode = 2;
} else {
  const pool = createPool(process.env.DATABASE_URL);
  try {
    const result = listing ? await listChatReports(pool)
      : inspection ? await readChatReport(pool, messageId)
        : await resolveChatReport(pool, messageId, operator.trim(), suspension ? Number(days) : undefined);
    if (result) console.log(JSON.stringify(result, null, 2));
    else {
      console.error(inspection ? 'Report not found.' : 'No pending report for this message.');
      process.exitCode = 1;
    }
  } catch {
    console.error('Chat moderation operation failed.');
    process.exitCode = 1;
  } finally {
    await pool.end();
  }
}
