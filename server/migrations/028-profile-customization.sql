CREATE TABLE profile_customizations (
  profile_id uuid PRIMARY KEY REFERENCES accounts(profile_id) ON DELETE CASCADE,
  summary text NOT NULL DEFAULT '' CHECK (char_length(summary) <= 500),
  theme text NOT NULL DEFAULT 'midnight' CHECK (theme IN ('midnight', 'emerald', 'violet', 'ember')),
  favorite_genres text[] NOT NULL DEFAULT '{}' CHECK (cardinality(favorite_genres) <= 6),
  show_friends boolean NOT NULL DEFAULT false,
  avatar text CHECK (octet_length(avatar) <= 350000),
  cover text CHECK (octet_length(cover) <= 350000)
);
