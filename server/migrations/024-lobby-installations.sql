ALTER TABLE catalog_lobby_compatibility ADD COLUMN installations jsonb NOT NULL DEFAULT '[]'
    CHECK (jsonb_typeof(installations) = 'array' AND jsonb_array_length(installations) <= 20);
