/*
 * Hand a connection from one thread to the next after ROLLBACK TO SAVEPOINT
 * has undone a positioned update.
 *
 * When a rollback undoes a positioned update, the driver reloads the cached
 * row of the cursor. The cursor's statement is not the one in the call, so
 * the reload must not leave the connection locked on its behalf. The thread
 * itself would see no error, but the next thread to use the connection
 * would wait for the lock.
 *
 * Three items are handled one at a time, each on its own worker thread, one
 * thread after the other: mark the item through an updatable cursor that
 * stays open, and for the second item take the mark back by rolling back to
 * a savepoint. Every item must get to its commit. A thread that has not
 * finished after TIMEOUT seconds fails the test.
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
#else
#include <pthread.h>
#include <unistd.h>
typedef pthread_t thread_t;
#define THREAD_FUNC void *
typedef void *(*thread_func_t)(void *);
#define THREAD_RETURN return NULL
#endif

#define TIMEOUT 10

/* whether items 1, 2 and 3 keep their mark */
static int	keep[] = {1, 0, 1};

static HSTMT items = SQL_NULL_HSTMT;
static HSTMT work = SQL_NULL_HSTMT;
static SQLINTEGER id;
static SQLCHAR note[20];
static SQLLEN id_ind, note_ind;
static volatile int finished;

/* run func on another thread and wait for it, at most TIMEOUT seconds */
static void
run_in_thread(thread_func_t func, void *arg)
{
	thread_t	t;
#ifndef WIN32
	int			i;
#endif

	finished = 0;
#ifdef WIN32
	t = CreateThread(NULL, 0, func, arg, 0, NULL);
	if (NULL == t)
#else
	if (0 != pthread_create(&t, NULL, func, arg))
#endif
	{
		printf("could not start a thread\n");
		exit(1);
	}
#ifdef WIN32
	if (WAIT_OBJECT_0 != WaitForSingleObject(t, TIMEOUT * 1000))
	{
		printf("thread did not finish\n");
		exit(1);
	}
	CloseHandle(t);
#else
	for (i = 0; i < TIMEOUT * 100 && !finished; i++)
		usleep(10000);
	if (!finished)
	{
		printf("thread did not finish\n");
		exit(1);
	}
	pthread_join(t, NULL);
#endif
}

static THREAD_FUNC
handle_item(void *arg)
{
	int			keep_mark = *(int *) arg;
	int			rc;

	rc = SQLFetchScroll(items, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", items);
	rc = SQLExecDirect(work, (SQLCHAR *) "savepoint item", SQL_NTS);
	CHECK_STMT_RESULT(rc, "savepoint failed", work);

	strcpy((char *) note, "ordered");
	note_ind = SQL_NTS;
	rc = SQLSetPos(items, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos update failed", items);

	if (keep_mark)
	{
		printf("item %d: marked\n", (int) id);
		rc = SQLExecDirect(work, (SQLCHAR *) "release savepoint item", SQL_NTS);
		CHECK_STMT_RESULT(rc, "release savepoint failed", work);
	}
	else
	{
		printf("item %d: mark taken back\n", (int) id);
		rc = SQLExecDirect(work, (SQLCHAR *) "rollback to savepoint item",
						   SQL_NTS);
		CHECK_STMT_RESULT(rc, "rollback to savepoint failed", work);
	}

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	printf("item %d: committed\n", (int) id);
	fflush(stdout);
	finished = 1;
	THREAD_RETURN;
}

int main(int argc, char **argv)
{
	int			rc;
	int			i;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &items);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &work);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(work, (SQLCHAR *)
					   "create temporary table savepoint_items "
					   "(id int4 primary key, note text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "create table failed", work);
	rc = SQLExecDirect(work, (SQLCHAR *)
					   "insert into savepoint_items "
					   "select generate_series(1, 3), 'new'", SQL_NTS);
	CHECK_STMT_RESULT(rc, "insert failed", work);

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr AUTOCOMMIT failed", conn);
	rc = SQLSetStmtAttr(items, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", items);
	rc = SQLSetStmtAttr(items, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", items);
	rc = SQLBindCol(items, 1, SQL_C_SLONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", items);
	rc = SQLBindCol(items, 2, SQL_C_CHAR, note, sizeof(note), &note_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", items);
	rc = SQLExecDirect(items, (SQLCHAR *)
					   "select id, note from savepoint_items order by id",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "select failed", items);

	for (i = 0; i < 3; i++)
		run_in_thread(handle_item, &keep[i]);

	/* the cursor shows the row of item 2 as it was before its update */
	for (i = 0; i < 3; i++)
	{
		rc = SQLFetchScroll(items, SQL_FETCH_ABSOLUTE, i + 1);
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", items);
		printf("cursor row %d: %d %s\n", i + 1, (int) id, note);
	}
	rc = SQLFreeHandle(SQL_HANDLE_STMT, items);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", items);

	/* and so does the table */
	rc = SQLExecDirect(work, (SQLCHAR *)
					   "select id, note from savepoint_items order by id",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "select failed", work);
	print_result(work);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, work);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", work);

	/* Clean up */
	test_disconnect();

	return 0;
}
