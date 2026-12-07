CREATE TABLE trial_claims (
  email_fingerprint TEXT PRIMARY KEY,
  account_id TEXT NOT NULL UNIQUE
) STRICT;
