CREATE TABLE IF NOT EXISTS users (
    username TEXT PRIMARY KEY,
    password_hash TEXT NOT NULL,
    salt TEXT NOT NULL DEFAULT '',
    balance REAL NOT NULL DEFAULT 0,
    role TEXT NOT NULL DEFAULT 'user'
);