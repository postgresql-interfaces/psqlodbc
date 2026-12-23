/*
 * A call on one statement must not act on the transaction that another
 * thread is working on through another statement on the same connection.
 *
 * Every statement-level call ends in DiscardStatementSvp(). That function
 * reads the rollback state kept in the connection to decide whether the
 * call has to be rolled back, and then clears that state. SQLGetData on a
 * row that has been fetched does not send a query. While another thread's
 * INSERT is executing, the rollback state in the connection is that
 * INSERT's, so SQLGetData must not act on it and must not clear it:
 *
 * - SQLGetData that fails (a bigint that does not fit SQL_C_SLONG) must
 *   not roll back the other thread's transaction (Protocol=7.4-1).
 * - SQLGetData that succeeds while the other thread's INSERT fails must
 *   not clear the state, or the INSERT is not rolled back to its
 *   savepoint and the transaction stays aborted (Protocol=7.4-2).
 *
 * The first two cases time the call with a sleep in the other thread's
 * INSERT. The driver passes them whether or not the call runs while the
 * INSERT executes, so they cannot fail by chance.
 *
 * The third case runs a catalog call that fails on the server, while
 * another thread keeps taking the connection lock with SQLGetInfo. The
 * catalog call runs its query through a statement of the driver's own.
 * The call must keep the connection lock until its rollback is done, or
 * the other thread can take the lock first and the rollback is skipped.
 * It loops, and every row must be committed every time.
 *
 * The fourth case reads a field of the IRD with Parse=1 in a transaction.
 * The driver looks up the column info through a statement of its own, but
 * SQLGetDescField() has no rollback state to end. It must return without
 * the connection lock, so a call from another thread must not wait. That
 * call takes milliseconds; the test gives it ten seconds. The case sets
 * Protocol=7.4-2. With Protocol=7.4-0 the driver sends the first catalog
 * query of SQLGetDescField() on the application's statement itself, which
 * keeps the connection lock after the call, and the case would fail.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifdef WIN32
typedef HANDLE thread_t;
#define THREAD_FUNC DWORD WINAPI
typedef DWORD (WINAPI *thread_func_t)(void *);
#define THREAD_RETURN return 0
#define sleep_ms(ms) Sleep(ms)
#else
#include <pthread.h>
#include <unistd.h>
typedef pthread_t thread_t;
#define THREAD_FUNC void *
typedef void *(*thread_func_t)(void *);
#define THREAD_RETURN return NULL
#define sleep_ms(ms) usleep((ms) * 1000)
#endif

#define INSERTS 3
#define CATALOG_ROUNDS 2000

static HSTMT hwriter = SQL_NULL_HSTMT;
static HSTMT hreader = SQL_NULL_HSTMT;
static const char **inserts;
static SQLRETURN insert_rc[INSERTS];
static volatile int done;
static volatile int other_done;

/* a lone 0xe9 is not valid UTF-8, so the server rejects a query with it */
static SQLCHAR rejected_name[] = "caf\xe9";

static void
start_thread(thread_t *t, thread_func_t func, void *arg)
{
#ifdef WIN32
	*t = CreateThread(NULL, 0, func, arg, 0, NULL);
	if (NULL == *t)
#else
	if (0 != pthread_create(t, NULL, func, arg))
#endif
	{
		printf("could not start a thread\n");
		exit(1);
	}
}

static void
join_thread(thread_t t)
{
#ifdef WIN32
	WaitForSingleObject(t, INFINITE);
	CloseHandle(t);
#else
	pthread_join(t, NULL);
#endif
}

static void
exec_sql(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

static int
count_rows(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLINTEGER	rows = -1;
	SQLLEN		ind;

	rc = SQLExecDirect(hstmt,
		(SQLCHAR *) "SELECT count(*) FROM rollback_threads", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT count(*) failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_SLONG, &rows, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
	return (int) rows;
}

static void
connect_with_table(char *protocol)
{
	SQLRETURN	rc;

	test_connect_ext(protocol);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hwriter);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hreader);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	exec_sql(hwriter, "CREATE TEMPORARY TABLE rollback_threads "
			 "(note text UNIQUE)");
}

static THREAD_FUNC
writer(void *arg)
{
	int		i;

	for (i = 0; i < INSERTS && inserts[i]; i++)
		insert_rc[i] = SQLExecDirect(hwriter, (SQLCHAR *) inserts[i],
									 SQL_NTS);
	THREAD_RETURN;
}

/*
 * Run the INSERTs in a thread and call SQLGetData on the other statement
 * while the second one, which takes a second, is executing.
 */
static void
test_getdata_during_insert(char *protocol, const char *title,
						   const char **stmts, SQLSMALLINT ctype)
{
	SQLRETURN	rc;
	SQLRETURN	getdata_rc;
	SQLRETURN	commit_rc;
	thread_t	writer_thread;
	char		buf[32];
	SQLLEN		ind;
	int			i;

	connect_with_table(protocol);
	printf("%s, %s\n", protocol, title);

	rc = SQLExecDirect(hreader, (SQLCHAR *) "SELECT 99999999999::bigint",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hreader);
	rc = SQLFetch(hreader);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hreader);

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "failed to turn autocommit off", conn);

	inserts = stmts;
	start_thread(&writer_thread, writer, NULL);
	/* the writer is in its second INSERT, in pg_sleep(1) */
	sleep_ms(500);
	getdata_rc = SQLGetData(hreader, 1, ctype, buf, sizeof(buf), &ind);
	join_thread(writer_thread);

	commit_rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);

	printf("SQLGetData returned %d; INSERTs returned", getdata_rc);
	for (i = 0; i < INSERTS && stmts[i]; i++)
		printf(" %d", insert_rc[i]);
	printf("; commit returned %d; ", commit_rc);
	SQLFreeStmt(hreader, SQL_CLOSE);
	printf("rows committed: %d\n", count_rows(hwriter));

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	test_disconnect();
}

static THREAD_FUNC
info_caller(void *arg)
{
	SQLCHAR		name[64];
	SQLSMALLINT	len;

	while (!done)
		SQLGetInfo(conn, SQL_DBMS_NAME, name, sizeof(name), &len);
	THREAD_RETURN;
}

/*
 * In each transaction: two INSERTs, a catalog call that fails, an INSERT,
 * and a commit, while another thread calls SQLGetInfo all the time.
 */
static void
test_catalog_error_during_getinfo(void)
{
	SQLRETURN	rc;
	thread_t	info_thread;
	int			i;
	int			failed_inserts = 0;
	int			failed_commits = 0;

	connect_with_table("Protocol=7.4-2");
	printf("Protocol=7.4-2, a catalog call fails while SQLGetInfo runs\n");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "failed to turn autocommit off", conn);

	done = 0;
	start_thread(&info_thread, info_caller, NULL);
	for (i = 0; i < CATALOG_ROUNDS; i++)
	{
		char	sql[64];
		int		j;

		for (j = 0; j < 3; j++)
		{
			if (2 == j)
			{
				/* on Windows the name is valid, and the call succeeds */
				SQLColumns(hreader, NULL, 0, NULL, 0,
						   rejected_name, SQL_NTS, NULL, 0);
				SQLFreeStmt(hreader, SQL_CLOSE);
			}
			snprintf(sql, sizeof(sql),
					 "INSERT INTO rollback_threads VALUES ('%d.%d')", i, j);
			rc = SQLExecDirect(hwriter, (SQLCHAR *) sql, SQL_NTS);
			if (!SQL_SUCCEEDED(rc))
				failed_inserts++;
			SQLFreeStmt(hwriter, SQL_CLOSE);
		}
		rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
		if (!SQL_SUCCEEDED(rc))
		{
			failed_commits++;
			SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
		}
	}
	done = 1;
	join_thread(info_thread);

	printf("%d rounds: INSERTs failed: %d; commits failed: %d; "
		   "rows committed: %d\n",
		   CATALOG_ROUNDS, failed_inserts, failed_commits,
		   count_rows(hwriter));

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	test_disconnect();
}

static THREAD_FUNC
select_caller(void *arg)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hwriter, (SQLCHAR *) "SELECT 1", SQL_NTS);
	printf("SELECT in the other thread returned %d\n", rc);
	SQLFreeStmt(hwriter, SQL_CLOSE);
	other_done = 1;
	THREAD_RETURN;
}

static void
test_ird_then_other_thread(void)
{
	SQLRETURN	rc;
	SQLHDESC	ird;
	SQLCHAR		name[64];
	SQLINTEGER	len;
	thread_t	other_thread;
	int			i;

	connect_with_table("Parse=1;Protocol=7.4-2");
	printf("Parse=1, SQLGetDescField on the IRD, then another thread\n");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "failed to turn autocommit off", conn);
	rc = SQLExecDirect(hreader,
		(SQLCHAR *) "SELECT note FROM rollback_threads", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hreader);
	rc = SQLGetStmtAttr(hreader, SQL_ATTR_IMP_ROW_DESC, &ird, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hreader);
	rc = SQLGetDescField(ird, 1, SQL_DESC_BASE_TABLE_NAME, name,
						 sizeof(name), &len);
	if (!SQL_SUCCEEDED(rc))
		name[0] = '\0';
	printf("SQLGetDescField returned %d: %s\n", rc, name);

	other_done = 0;
	start_thread(&other_thread, select_caller, NULL);
	for (i = 0; i < 100 && !other_done; i++)
		sleep_ms(100);
	if (!other_done)
	{
		printf("the other thread waited for ten seconds\n");
		fflush(stdout);
		exit(1);
	}
	join_thread(other_thread);

	SQLFreeStmt(hreader, SQL_CLOSE);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	test_disconnect();
}

int
main(int argc, char **argv)
{
	static const char *all_succeed[INSERTS] = {
		"INSERT INTO rollback_threads VALUES ('first')",
		"INSERT INTO rollback_threads SELECT 'second' FROM pg_sleep(1)",
		NULL
	};
	static const char *second_fails[INSERTS] = {
		"INSERT INTO rollback_threads VALUES ('first')",
		"INSERT INTO rollback_threads SELECT 'first' FROM pg_sleep(1)",
		"INSERT INTO rollback_threads VALUES ('third')"
	};

	/*
	 * Protocol=7.4-1 rolls back the transaction when a call fails. The
	 * failing SQLGetData did not send a query, so it must not roll back.
	 */
	test_getdata_during_insert("Protocol=7.4-1",
							   "SQLGetData fails while an INSERT succeeds",
							   all_succeed, SQL_C_SLONG);

	/*
	 * Protocol=7.4-2 rolls back only the statement that fails. Here that
	 * is the second INSERT, not the SQLGetData that succeeds.
	 */
	test_getdata_during_insert("Protocol=7.4-2",
							   "SQLGetData succeeds while an INSERT fails",
							   second_fails, SQL_C_CHAR);

	test_catalog_error_during_getinfo();

	test_ird_then_other_thread();

	return 0;
}
