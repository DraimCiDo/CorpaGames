CREATE INDEX direct_messages_retention ON direct_messages (sent_at, id);
CREATE INDEX game_lobbies_retention ON game_lobbies (expires_at, id);
CREATE INDEX account_sessions_retention ON account_sessions (expires_at, id);
CREATE INDEX account_email_challenges_retention ON account_email_challenges (expires_at, account_id, purpose);
CREATE INDEX legacy_contact_transfers_retention ON legacy_contact_transfers (expires_at, issuer_id);
CREATE INDEX account_profile_reports_retention ON account_profile_reports (resolved_at, id) WHERE resolution IS NOT NULL;
