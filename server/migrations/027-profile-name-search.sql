CREATE INDEX accounts_public_name_search
  ON accounts (lower(display_name) text_pattern_ops)
  WHERE visibility = 'public';
