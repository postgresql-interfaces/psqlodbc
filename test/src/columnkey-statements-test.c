/*
 * Test that asking for SQL_CA_SS_COLUMN_KEY (1212) on a result that comes
 * from several tables leaves no statement behind (issue #259). The driver
 * reads each table's primary key with an internal statement, and one that
 * is not freed stays attached to the connection until it closes. MSDASQL
 * asks for the field for every updatable ADO recordset, so an application
 * that opens many of them on one connection runs out of statements.
 *
 * The driver records the tables of a join only when it parses the
 * statement itself, so the test connects with Parse=1.
 *
 * A statement left behind changes no output an application sees, so the
 * test measures the bytes the process has allocated and not freed. Where
 * the C library cannot report that, the test prints the line a clean run
 * prints.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <malloc/malloc.h>
#define HAVE_HEAP_IN_USE
#elif defined(__GLIBC__)
#include <malloc.h>
#define HAVE_HEAP_IN_USE
#endif

#include "common.h"

#define	SQL_CA_SS_COLUMN_KEY	1212

/*
 * A statement left behind holds well over a kilobyte, so 200 rounds that
 * each leave one grow the heap by more than 200 kB. A clean driver grows it
 * by a few hundred bytes at most over the same rounds, from the C library's
 * own bookkeeping, so a limit of 64 bytes per round keeps both cases apart.
 */
#define	ROUNDS			200
#define	WARMUP_ROUNDS	10
#define	BYTES_PER_ROUND	64

#ifdef HAVE_HEAP_IN_USE
static size_t
heap_in_use(void)
{
#if defined(__APPLE__)
	malloc_statistics_t st;

	malloc_zone_statistics(NULL, &st);
	return st.size_in_use;
#elif defined(__GLIBC__) && (__GLIBC__ > 2 || \
	(__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
	return mallinfo2().uordblks;
#else
	return (size_t) (unsigned int) mallinfo().uordblks;
#endif
}
#endif

static void
run_sql(const char *sql)
{
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLRETURN	rc;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/*
 * Run the join on a new statement, ask for the column key of its first
 * column, and free the statement. Return the column key.
 */
static SQLLEN
column_key_of_join(void)
{
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLRETURN	rc;
	SQLLEN		key = -1;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT ck_t1.id, ck_t1.a, ck_t2.id, ck_t2.b "
		"FROM ck_t1 JOIN ck_t2 ON ck_t2.t1_id = ck_t1.id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLColAttribute(hstmt, 1, SQL_CA_SS_COLUMN_KEY, NULL, 0, NULL,
						 &key);
	CHECK_STMT_RESULT(rc, "SQLColAttribute failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	return key;
}

int main(int argc, char **argv)
{
	int			i;
	SQLLEN		key;
#ifdef HAVE_HEAP_IN_USE
	size_t		before = 0, after, limit;
#endif

	test_connect_ext("Parse=1");

	run_sql("DROP TABLE IF EXISTS ck_t2");
	run_sql("DROP TABLE IF EXISTS ck_t1");
	run_sql("CREATE TABLE ck_t1 (id int PRIMARY KEY, a text)");
	run_sql("CREATE TABLE ck_t2 (id int PRIMARY KEY, t1_id int, b text)");
	run_sql("INSERT INTO ck_t1 VALUES (1, 'x')");
	run_sql("INSERT INTO ck_t2 VALUES (1, 1, 'y')");

	key = column_key_of_join();
	printf("column key of ck_t1.id: %ld\n", (long) key);

	/*
	 * The first rounds allocate what the connection keeps for its whole
	 * life, so measure only after them.
	 */
	for (i = 0; i < WARMUP_ROUNDS; i++)
		column_key_of_join();
#ifdef HAVE_HEAP_IN_USE
	before = heap_in_use();
#endif
	for (i = 0; i < ROUNDS; i++)
		column_key_of_join();
#ifdef HAVE_HEAP_IN_USE
	after = heap_in_use();
	limit = (size_t) ROUNDS * BYTES_PER_ROUND;
	if (after > before && after - before > limit)
		printf("the heap grew by %lu bytes over %d rounds, more than %lu\n",
			   (unsigned long) (after - before), ROUNDS,
			   (unsigned long) limit);
	else
#endif
		printf("the heap did not grow over the repeated rounds\n");

	run_sql("DROP TABLE ck_t2");
	run_sql("DROP TABLE ck_t1");

	test_disconnect();

	return 0;
}
