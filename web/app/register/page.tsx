import AuthForm from '../auth-form';

export const metadata = { title: 'Регистрация' };

export default async function RegisterPage({ searchParams }: { searchParams: Promise<{ error?: string }> }) {
  return <AuthForm registration error={(await searchParams).error} />;
}
