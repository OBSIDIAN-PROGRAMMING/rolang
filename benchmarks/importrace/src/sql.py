import sqlite3
db = sqlite3.connect(":memory:")
db.execute("create table t(id integer primary key, name text, age integer)")
with db:
    db.executemany("insert into t values(?,?,?)", [(i, f"n{i}", i % 100) for i in range(150000)])
row = db.execute("select sum(age), count(*) from t").fetchone()
print(f"total={row[0]} n={row[1]}")
