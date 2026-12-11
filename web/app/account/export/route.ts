import { platform, sessionToken } from '../../platform';

export const dynamic = 'force-dynamic';
export async function GET(request: Request) {
  const token = await sessionToken();
  if (!token) return Response.redirect(new URL('/login', request.url));
  const response = await platform('/v1/me/export', {
    headers: { authorization: `Bearer ${token}` }, signal: AbortSignal.timeout(120_000),
  });
  if (response.status === 401) return Response.redirect(new URL('/login', request.url));
  if (!response.ok) return new Response('Не удалось подготовить экспорт. Попробуйте позже.', {
    status: response.status, headers: { 'cache-control': 'private, no-store', 'content-type': 'text/plain; charset=utf-8' },
  });
  return new Response(response.body, { headers: {
    'content-type': 'application/x-ndjson', 'cache-control': 'private, no-store',
    'x-content-type-options': 'nosniff',
    'content-disposition': response.headers.get('content-disposition') ?? 'attachment; filename="corpagames-account.jsonl"',
  } });
}
