#pragma once
#include "base.h"
#include "sqlite3.h"
struct Row {
    int64_t id;
    wstring title, time;
    int kind = 1;
    bool star = false;
    wstring label;
    int slot = 0;
    Pic thumb;
    ComPtr<ID2D1Bitmap> bitmap;
};
struct Statement {
    sqlite3_stmt* s{};
    Statement(sqlite3* db, const char* sql) {
        need(sqlite3_prepare_v2(db, sql, -1, &s, nullptr) == SQLITE_OK);
    }
    ~Statement() { sqlite3_finalize(s); }
    void str(int i, const wstring& val) {
        need(sqlite3_bind_text16(s, i, val.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    }
    void blob(int i, const Bytes& val) {
        need(sqlite3_bind_blob64(s, i, val.data(), val.size(), SQLITE_TRANSIENT) == SQLITE_OK);
    }
    void num(int i, int64_t val) { need(sqlite3_bind_int64(s, i, val) == SQLITE_OK); }
    bool step() {
        int rc = sqlite3_step(s);
        need(rc == SQLITE_ROW || rc == SQLITE_DONE);
        return rc == SQLITE_ROW;
    }
    wstring text(int i) {
        auto p = (const wchar_t*)sqlite3_column_text16(s, i);
        return p ? p : L"";
    }
    Bytes bytes(int i) {
        auto p = (const BYTE*)sqlite3_column_blob(s, i);
        return p ? Bytes(p, p + sqlite3_column_bytes(s, i)) : Bytes{};
    }
};
class Store {
    sqlite3* db{};
    void exec(const char* sql) { need(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK); }

  public:
    Store() = default;
    Store(const Store&) = delete;
    ~Store() {
        if (db)
            sqlite3_close(db);
    }
    void open(const fs::path& path) {
        if (db)
            return;
        try {
            need(sqlite3_open16(path.c_str(), &db) == SQLITE_OK);
            sqlite3_busy_timeout(db, 1500);
            exec("PRAGMA secure_delete=ON; PRAGMA cache_size=-768; CREATE TABLE IF NOT EXISTS history(id "
                 "INTEGER PRIMARY KEY AUTOINCREMENT,title TEXT NOT NULL,image BLOB,preview BLOB,stamp TEXT "
                 "DEFAULT (datetime('now','localtime')));");
            if (sqlite3_table_column_metadata(db, nullptr, "history", "kind", nullptr, nullptr, nullptr,
                                              nullptr, nullptr) != SQLITE_OK) {
                exec("BEGIN IMMEDIATE;ALTER TABLE history ADD kind INTEGER DEFAULT 1;ALTER TABLE history "
                     "ADD payload BLOB;"
                     "ALTER TABLE history ADD used INTEGER DEFAULT 0;ALTER TABLE history ADD star INTEGER "
                     "DEFAULT 0;"
                     "ALTER TABLE history ADD label TEXT DEFAULT '';UPDATE history SET used=id,kind=CASE "
                     "WHEN image IS NULL THEN 1 ELSE 3 END;"
                     "CREATE INDEX recency ON history(used);COMMIT;");
            }
            if (sqlite3_table_column_metadata(db, nullptr, "history", "slot", nullptr, nullptr, nullptr,
                                              nullptr, nullptr) != SQLITE_OK)
                exec("ALTER TABLE history ADD slot INTEGER DEFAULT 0");
            exec("CREATE TABLE IF NOT EXISTS prefs(cap INTEGER); INSERT INTO prefs SELECT 200 WHERE NOT "
                 "EXISTS(SELECT 1 FROM prefs);");
        } catch (...) {
            if (db)
                sqlite3_close(db);
            db = nullptr;
            throw;
        }
    }

    int cap() {
        Statement q(db, "SELECT cap FROM prefs");
        need(q.step());
        return sqlite3_column_int(q.s, 0);
    }
    void trim() {
        exec("UPDATE history SET used=0 WHERE id IN (SELECT id FROM history WHERE used>0 ORDER BY used "
             "DESC LIMIT -1 OFFSET (SELECT cap FROM prefs));DELETE FROM history WHERE used=0 AND star=0;");
    }
    void capacity(int n) {
        need(n >= 1 && n <= 500);
        Statement q(db, "UPDATE prefs SET cap=?");
        q.num(1, n);
        q.step();
        trim();
    }
    void put(wstring title, const Pic& pic = {}, int kind = 1, const Bytes& payload = {},
             bool favorite = false) {
        Bytes full, thumb;
        if (pic) {
            kind = 3;
            title = L"图片   " + to_wstring(pic->w) + L" × " + to_wstring(pic->h);
            full = png(*pic);
            thumb = png(*decode({}, &full, 96));
        }
        exec("BEGIN IMMEDIATE");
        try {
            Statement add(db, "INSERT INTO history(title,image,preview,kind,payload) SELECT ?1,?2,?3,?4,?5 "
                              "WHERE NOT EXISTS(SELECT 1 FROM history WHERE title=?1 AND kind=?4 AND image "
                              "IS ?2 AND payload IS ?5)");
            add.str(1, title);
            if (pic) {
                add.blob(2, full);
                add.blob(3, thumb);
            }
            add.num(4, kind);
            if (!payload.empty())
                add.blob(5, payload);
            add.step();
            Statement touch(
                db, "UPDATE history SET stamp=datetime('now','localtime'), used=(SELECT "
                    "COALESCE(MAX(used),0)+1 FROM history),star=CASE WHEN ? THEN (SELECT MAX(star)+1 FROM "
                    "history) ELSE star END WHERE title=? AND kind=? AND image IS ? AND payload IS ?");
            touch.num(1, favorite);
            touch.str(2, title);
            touch.num(3, kind);
            if (pic)
                touch.blob(4, full);
            if (!payload.empty())
                touch.blob(5, payload);
            touch.step();
            trim();
            exec("COMMIT");
        } catch (...) {
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
    }
    void star(int64_t id, bool on) {
        Statement q(db, on ? "UPDATE history SET star=(SELECT MAX(star)+1 FROM history) WHERE id=?"
                           : "UPDATE history SET star=0,slot=0,label='' WHERE id=?");
        q.num(1, id);
        q.step();
        trim();
    }
    void bind(int64_t id, int slot) {
        need(slot >= 0 && slot <= 9);
        Statement q(db, "UPDATE history SET slot=CASE WHEN id=?1 THEN ?2 ELSE 0 END WHERE star>0 AND "
                        "(id=?1 OR slot=?2)");
        q.num(1, id);
        q.num(2, slot);
        q.step();
    }
    vector<std::pair<int, int64_t>> bindings() {
        Statement q(db, "SELECT slot,id FROM history WHERE star>0 AND slot BETWEEN 1 AND 9");
        vector<std::pair<int, int64_t>> v;
        while (q.step())
            v.emplace_back(sqlite3_column_int(q.s, 0), sqlite3_column_int64(q.s, 1));
        return v;
    }
    void rename(int64_t id, const wstring& label) {
        Statement q(db, "UPDATE history SET label=? WHERE id=? AND star>0");
        q.str(1, label);
        q.num(2, id);
        q.step();
    }
    void remove(int64_t id) {
        Statement q(db, "UPDATE history SET used=0 WHERE id=?");
        q.num(1, id);
        q.step();
        trim();
    }
    void clear(bool favorites) {
        exec("BEGIN IMMEDIATE");
        try {
            exec(favorites ? "UPDATE history SET star=0,slot=0,label=''" : "UPDATE history SET used=0");
            trim();
            exec("COMMIT");
        } catch (...) {
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
    }
    vector<Row> find(const wstring& term, int kind = 0, bool favorites = false) {
        Statement q(db, "SELECT id,substr(title,1,160),substr(stamp,6,11),preview,kind,star>0,label,slot "
                        "FROM history WHERE (CASE WHEN ?1 THEN star ELSE used END)>0 AND (?2=0 OR kind=?2) "
                        "AND (instr(lower(title),lower(?3)) OR instr(lower(label),lower(?3))) ORDER BY "
                        "CASE WHEN ?1 THEN star ELSE used END DESC");
        q.num(1, favorites);
        q.num(2, kind);
        q.str(3, term);
        vector<Row> rows;
        while (q.step()) {
            Row r{sqlite3_column_int64(q.s, 0),
                  q.text(1),
                  q.text(2),
                  sqlite3_column_int(q.s, 4),
                  sqlite3_column_int(q.s, 5) != 0,
                  q.text(6),
                  sqlite3_column_int(q.s, 7)};
            for (auto& c : r.title)
                if (c < 32)
                    c = ' ';
            auto data = q.bytes(3);
            if (!data.empty())
                r.thumb = decode({}, &data, 96);
            rows.push_back(std::move(r));
        }
        return rows;
    }
    struct Content {
        wstring first;
        Pic second;
        int kind;
        Bytes payload;
    };
    Content read(int64_t id) {
        Statement q(db, "SELECT title,image,kind,payload FROM history WHERE id=?");
        q.num(1, id);
        need(q.step());
        auto data = q.bytes(1);
        return {q.text(0), data.empty() ? Pic{} : decode({}, &data), sqlite3_column_int(q.s, 2),
                q.bytes(3)};
    }
};
