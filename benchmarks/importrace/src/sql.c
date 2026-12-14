#include <stdio.h>
#include <stdint.h>
#include <sqlite3.h>
int main(void){
  sqlite3*db; sqlite3_open(":memory:",&db);
  char*err=0; sqlite3_exec(db,"create table t(id integer primary key, name text, age integer)",0,0,&err);
  sqlite3_exec(db,"begin",0,0,&err);
  sqlite3_stmt*st; sqlite3_prepare_v2(db,"insert into t values(?,?,?)",-1,&st,0);
  char buf[32];
  for(int64_t i=0;i<150000;i++){
    snprintf(buf,sizeof buf,"n%lld",(long long)i);
    sqlite3_bind_int64(st,1,i); sqlite3_bind_text(st,2,buf,-1,SQLITE_TRANSIENT); sqlite3_bind_int64(st,3,i%100);
    sqlite3_step(st); sqlite3_reset(st);
  }
  sqlite3_exec(db,"commit",0,0,&err);
  sqlite3_stmt*q; sqlite3_prepare_v2(db,"select sum(age), count(*) from t",-1,&q,0);
  if(sqlite3_step(q)==SQLITE_ROW) printf("total=%lld n=%lld\n",(long long)sqlite3_column_int64(q,0),(long long)sqlite3_column_int64(q,1));
  return 0;
}
