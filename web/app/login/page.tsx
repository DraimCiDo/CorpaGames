import AuthForm from '../auth-form';

export const metadata = { title: 'Вход' };

export default async function LoginPage({ searchParams }: { searchParams: Promise<{ error?: string; passwordReset?: string; deleted?: string }> }) {
  const { error, passwordReset, deleted } = await searchParams;
  return <AuthForm registration={false} error={error} passwordReset={passwordReset === '1'} deleted={deleted === '1'} />;
}
