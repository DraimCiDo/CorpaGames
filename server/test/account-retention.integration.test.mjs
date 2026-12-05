import assert from 'node:assert/strict';
import { randomBytes, randomUUID } from 'node:crypto';
import { execFile } from 'node:child_process';
import { promisify } from 'node:util';
import { test } from 'node:test';
import pg from 'pg';
import { migrateDatabase } from '../dist/database.js';
import { accountRetentionLock, collectAccountData } from '../dist/account-retention.js';
const connectionString = process.env.TEST_DATABASE_URL;
const execute = promisify(execFile);

test('account cleanup previews bounded batches, preserves live data and pending reports, and rolls back failures', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async context => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  context.after(async () => { await pool.end(); await admin.query(`DROP SCHEMA ${schema} CASCADE`); await admin.end(); });
  await migrateDatabase(pool);
  const users = (await pool.query(`INSERT INTO accounts(issuer,subject) VALUES ('fixture','a'),('fixture','b') RETURNING id,profile_id`)).rows;
  const [a,b] = users;
  const game = randomUUID();
  await pool.query("INSERT INTO catalog_games(id,title) VALUES ($1,'Retention fixture')", [game]);
  await pool.query("INSERT INTO catalog_lobby_modes VALUES ($1,'online_coop')", [game]);
  for (const [user, expired] of [[a,true],[b,false]]) {
    const offset = expired ? "- interval '1 day'" : "+ interval '1 day'";
    await pool.query(`INSERT INTO account_sessions(token_hash,account_id,expires_at) VALUES ($1,$2,clock_timestamp() ${offset})`, [randomBytes(32),user.id]);
    await pool.query(`INSERT INTO account_email_challenges(account_id,purpose,token_hash,expires_at)
      VALUES ($1,'verify',$2,clock_timestamp() ${offset})`, [user.id, randomBytes(32)]);
    await pool.query(`INSERT INTO legacy_contact_transfers(issuer_id,token_hash,issuer_key,recipient_key,expires_at)
      VALUES ($1,$2,$3,$4,clock_timestamp() ${offset})`, [user.profile_id,randomBytes(32),'a'.repeat(64),'b'.repeat(64)]);
    const lobby = (await pool.query(`INSERT INTO game_lobbies(owner_id,game_id,mode,visibility,capacity,expires_at)
      VALUES ($1,$2,'online_coop','public',4,clock_timestamp() ${offset}) RETURNING id`, [user.profile_id,game])).rows[0].id;
    await pool.query('INSERT INTO game_lobby_members(lobby_id,profile_id) VALUES ($1,$2)', [lobby,user.profile_id]);
    await pool.query("INSERT INTO game_lobby_messages(lobby_id,sender_id,client_id,body) VALUES ($1,$2,$3,'room message')", [lobby,user.profile_id,randomUUID()]);
  }
  const message = async (body, days) => (await pool.query(`INSERT INTO direct_messages
    (low_profile_id,high_profile_id,sender_id,client_id,body,sent_at)
    VALUES (LEAST($1::uuid,$2::uuid),GREATEST($1::uuid,$2::uuid),$1,$3,$4,clock_timestamp()-$5::int*interval '1 day') RETURNING id`,
  [a.profile_id,b.profile_id,randomUUID(),body,days])).rows[0].id;
  await message('expired',450);
  const resolvedOld = await message('old resolved report',500);
  const pending = await message('pending report',500);
  const recentlyResolved = await message('recently resolved report',500);
  await message('fresh',0);
  await pool.query(`INSERT INTO chat_message_reports(message_id,reporter_id,reason,created_at)
    VALUES ($1,$2,'other',clock_timestamp()-interval '400 days')`, [pending,b.profile_id]);
  for (const [id,days] of [[resolvedOld,400],[recentlyResolved,1]])
    await pool.query(`INSERT INTO chat_message_reports(message_id,reporter_id,reason,created_at,resolution,resolved_at,resolved_by)
      VALUES ($1,$2,'other',clock_timestamp()-interval '400 days','dismiss',clock_timestamp()-$3::int*interval '1 day','fixture')`, [id,b.profile_id,days]);
  await pool.query(`INSERT INTO account_profile_reports(reporter_id,target_id,client_id,reason,created_at,resolution,resolved_at,resolved_by)
    VALUES ($1,$2,$3,'other',clock_timestamp()-interval '500 days','dismiss',clock_timestamp()-interval '400 days','fixture'),
      ($1,$2,$4,'other',clock_timestamp()-interval '500 days',NULL,NULL,NULL)`, [a.profile_id,b.profile_id,randomUUID(),randomUUID()]);
  const preview = await collectAccountData(pool, { batchSize: 1 });
  assert.equal(preview.applied, false);
  assert.deepEqual(preview.candidates, { lobbies:1, sessions:1, emailCodes:1, contactTransfers:1, messages:1, resolvedProfileReports:1 });
  assert.ok(Object.values(preview.deleted).every(count => count === 0));
  assert.equal((await pool.query('SELECT 1 FROM direct_messages')).rowCount,5);
  const lock = await pool.connect();
  try {
    await lock.query('BEGIN'); await lock.query('SELECT pg_advisory_xact_lock($1)',[accountRetentionLock]);
    assert.deepEqual(await collectAccountData(pool,{apply:true}), { status:'busy',applied:false });
    await lock.query('ROLLBACK');
  } finally { lock.release(); }
  await pool.query(`CREATE FUNCTION reject_cleanup() RETURNS trigger LANGUAGE plpgsql AS $$
    BEGIN RAISE EXCEPTION 'fixture rollback'; END $$;
    CREATE TRIGGER reject_cleanup BEFORE DELETE ON direct_messages FOR EACH ROW EXECUTE FUNCTION reject_cleanup()`);
  await assert.rejects(() => collectAccountData(pool,{apply:true}));
  for (const table of ['game_lobbies','account_sessions','account_email_challenges','legacy_contact_transfers'])
    assert.equal((await pool.query(`SELECT 1 FROM ${table}`)).rowCount,2);
  await pool.query('DROP TRIGGER reject_cleanup ON direct_messages');
  const scoped = new URL(connectionString); scoped.searchParams.set('options','-c search_path='+schema);
  const environment = { ...process.env,DATABASE_URL:scoped.href };
  const cli = await execute(process.execPath,['dist/collect-account-data.js','--batch-size','1'], { env:environment });
  assert.equal(JSON.parse(cli.stdout).applied,false);
  assert.equal((await pool.query('SELECT 1 FROM direct_messages')).rowCount,5);
  await assert.rejects(() => execute(process.execPath,['dist/collect-account-data.js','--batch-size','0'],{env:environment}),
    error => error.code === 1 && !error.stderr.includes(scoped.href));
  const first = await collectAccountData(pool,{apply:true,batchSize:1});
  assert.ok(Object.values(first.deleted).every(count => count === 1));
  const second = await collectAccountData(pool,{apply:true});
  assert.equal(second.deleted.messages,1);
  assert.deepEqual((await pool.query('SELECT body FROM direct_messages ORDER BY body')).rows.map(row=>row.body),
    ['fresh','pending report','recently resolved report']);
  assert.equal((await pool.query('SELECT 1 FROM game_lobby_messages')).rowCount,1);
  assert.equal((await pool.query('SELECT 1 FROM account_profile_reports')).rowCount,1);
  for (const table of ['game_lobbies','account_sessions','account_email_challenges','legacy_contact_transfers'])
    assert.equal((await pool.query(`SELECT 1 FROM ${table}`)).rowCount,1);
  const applied = await execute(process.execPath,['dist/collect-account-data.js','--apply'],{env:environment});
  assert.ok(Object.values(JSON.parse(applied.stdout).deleted).every(count=>count===0));
});
