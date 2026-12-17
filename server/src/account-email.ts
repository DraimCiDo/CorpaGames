export type AccountEmail = { to: string; purpose: 'verify' | 'reset'; code: string };
export type SendAccountEmail = (message: AccountEmail) => Promise<void>;

export function configuredAccountEmail(env: NodeJS.ProcessEnv, request: typeof fetch = fetch): SendAccountEmail | undefined {
  const key = env.ACCOUNT_EMAIL_API_KEY;
  const from = env.ACCOUNT_EMAIL_FROM;
  if (!key && !from) return undefined;
  if (!key || !from || /[\r\n]/.test(from)) throw new Error('Account email requires API key and sender');
  return async ({ to, purpose, code }) => {
    const verification = purpose === 'verify';
    const response = await request('https://api.resend.com/emails', {
      method: 'POST', redirect: 'error', signal: AbortSignal.timeout(5_000),
      headers: { authorization: `Bearer ${key}`, 'content-type': 'application/json' },
      body: JSON.stringify({ from, to: [to],
        subject: verification ? 'Confirm your CorpaGames email' : 'Reset your CorpaGames password',
        text: `${verification ? 'Email confirmation' : 'Password reset'} code:\n\n${code}\n\nPaste this code in CorpaGames. It expires in ${verification ? 30 : 15} minutes. If you did not request it, ignore this email.`,
      }),
    });
    // Never log a provider response which could include the recipient or code.
    await response.body?.cancel();
    if (!response.ok) throw new Error('Account email delivery failed');
  };
}
