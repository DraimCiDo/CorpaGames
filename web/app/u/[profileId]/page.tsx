import { notFound } from 'next/navigation';
import type { Metadata } from 'next';
import ShareLink from '../../share-link';
import { platform, profileIdPattern, publicProfileUrl } from '../../platform';
import type { PublicProfile } from '../../platform';

type Params = { params: Promise<{ profileId: string }> };

export async function generateMetadata({ params }: Params): Promise<Metadata> {
  const { profileId } = await params;
  return { title: 'Профиль', alternates: profileIdPattern.test(profileId) ? { canonical: publicProfileUrl(profileId) } : undefined };
}

export default async function ProfilePage({ params }: Params) {
  const { profileId } = await params;
  if (!profileIdPattern.test(profileId)) notFound();
  const response = await platform(`/v1/profiles/${profileId}`);
  if (response.status === 404) notFound();
  if (!response.ok) return <section className="surface"><h1>Профиль</h1><p role="alert">Сервер профилей временно недоступен.</p></section>;
  const profile = await response.json() as PublicProfile;
  return <section className="surface account">
    <h1>{profile.displayName || 'Профиль игрока'}</h1>
    <ShareLink url={publicProfileUrl(profile.profileId)} />
  </section>;
}
