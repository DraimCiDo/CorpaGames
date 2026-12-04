import AuthForm from '../auth-form';

export const metadata = { title: 'Вход' };

export default async function LoginPage({ searchParams }: { searchParams: Promise<{ error?: string }> }) {
  return <AuthForm registration={false} error={(await searchParams).error} />;
}
