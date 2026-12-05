import assert from 'node:assert/strict';
import { test } from 'node:test';
import { buildApp } from '../dist/app.js';
import { configuredRetentionPolicy } from '../dist/account-retention.js';

test('retention policy validates its period and remains publicly readable during a database outage', async () => {
  assert.equal(configuredRetentionPolicy({}).messageDays,365);
  for (const value of ['0','3651','1e3','-1','365.5'])
    assert.throws(()=>configuredRetentionPolicy({ACCOUNT_MESSAGE_RETENTION_DAYS:value}));
  const policy=configuredRetentionPolicy({ACCOUNT_MESSAGE_RETENTION_DAYS:'30'});
  const app=await buildApp({checkDatabase:async()=>{throw new Error('offline')},resolveGame:async()=>null,
    resolveGameById:async()=>null,retentionPolicy:policy});
  try {
    const response=await app.inject({method:'GET',url:'/v1/retention-policy'});
    assert.equal(response.statusCode,200);
    assert.equal(response.headers['cache-control'],'no-store');
    assert.deepEqual(response.json(),policy);
    assert.equal((await app.inject({method:'GET',url:'/health/ready'})).statusCode,503);
  } finally {await app.close();}
});
