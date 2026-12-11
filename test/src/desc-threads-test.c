/*
 * Change a statement's implicit descriptors on one thread while another
 * thread is in calls on that statement.
 *
 * The descriptor functions used to take no lock, so SQLSetDescField on a
 * statement's ARD could free or reallocate the column bindings that a
 * SQLFetch on another thread was walking.  For an implicit descriptor
 * they now take the owning statement's lock; SQLCopyDesc between two
 * statements' descriptors takes both, in a fixed order.
 *
 * SQLGetDescFieldW records a name too long for the caller's buffer as an
 * error of the descriptor.  It must record it under the same lock as the
 * read, or two threads reading long names from one IRD free the same
 * error text twice.
 *
 * Explicit descriptors are kept in an array of the connection, which
 * SQLAllocHandle reallocates when it is full.  SQLFreeHandle must clear the
 * descriptor's slot under the connection lock, because SQLAllocHandle on
 * another thread may replace the array.  Otherwise the slot is cleared in
 * the old array, and the freed descriptor stays in the new one for
 * SQLDisconnect to write to.
 *
 * A race can't be shown deterministically: this is a stress test that
 * checks the calls work, the fetches return every row, two SQLCopyDesc
 * calls in opposite directions don't deadlock, two threads can read
 * truncated names from the same IRD, and several threads can allocate and
 * free explicit descriptors on one connection.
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
typedef pthread_t thread_t;
#define THREAD_FUNC void *
typedef void *(*thread_func_t)(void *);
#define THREAD_RETURN return NULL
#endif

#define QUERIES 200
#define ROWS 100
#define COPIES 5000
#define NAME_READS 100000
#define ALLOCATORS 4
#define MAX_DESCS 100

static HSTMT hstmt1 = SQL_NULL_HSTMT;
static HSTMT hstmt2 = SQL_NULL_HSTMT;
static HSTMT hstmt3 = SQL_NULL_HSTMT;
static SQLHDESC ard1, ard2, ard3, ird1;
static volatile int done;
static int rows_fetched;
static int binder_errors;
static int copy_errors;
static int name_errors;
static int fetch_failed;

static SQLINTEGER fetch_buf, binder_buf;
static SQLLEN fetch_ind, binder_ind;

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

/* run a query over and over and fetch every row through the ARD */
static THREAD_FUNC
fetcher(void *arg)
{
	int		i;
	SQLRETURN	rc;

	for (i = 0; i < QUERIES; i++)
	{
		rc = SQLExecDirect(hstmt1, (SQLCHAR *) "SELECT g FROM generate_series(1, 100) g", SQL_NTS);
		if (!SQL_SUCCEEDED(rc))
		{
			print_diag("SQLExecDirect failed", SQL_HANDLE_STMT, hstmt1);
			break;
		}
		while (SQL_SUCCEEDED(rc = SQLFetch(hstmt1)))
			rows_fetched++;
		if (SQL_NO_DATA != rc && !fetch_failed++)
			print_diag("SQLFetch failed", SQL_HANDLE_STMT, hstmt1);
		SQLFreeStmt(hstmt1, SQL_CLOSE);
	}
	done = 1;
	THREAD_RETURN;
}

/*
 * Grow the ARD's binding array and shrink it again, which reallocates it,
 * and bind its column to another buffer.  (A count of 0 would free the
 * array, and the driver then refuses to fetch.)
 */
static THREAD_FUNC
binder(void *arg)
{
	SQLRETURN	rc;
	SQLINTEGER	count;

	while (!done)
	{
		rc = SQLSetDescField(ard1, 0, SQL_DESC_COUNT, (SQLPOINTER) 3, 0);
		if (!SQL_SUCCEEDED(rc))
			binder_errors++;
		rc = SQLSetDescField(ard1, 0, SQL_DESC_COUNT, (SQLPOINTER) 1, 0);
		if (!SQL_SUCCEEDED(rc))
			binder_errors++;
		rc = SQLSetDescRec(ard1, 1, SQL_C_LONG, 0, sizeof(binder_buf), 0, 0,
						   &binder_buf, &binder_ind, &binder_ind);
		if (!SQL_SUCCEEDED(rc))
			binder_errors++;
		rc = SQLGetDescField(ard1, 0, SQL_DESC_COUNT, &count, sizeof(count), NULL);
		if (!SQL_SUCCEEDED(rc))
			binder_errors++;
	}
	THREAD_RETURN;
}

/* copy one statement's ARD to the other's, COPIES times */
static THREAD_FUNC
copier(void *arg)
{
	int		forward = *(int *) arg;
	int		i;

	for (i = 0; i < COPIES; i++)
	{
		if (!SQL_SUCCEEDED(forward ? SQLCopyDesc(ard2, ard3) : SQLCopyDesc(ard3, ard2)))
			copy_errors++;
	}
	THREAD_RETURN;
}

/* read a column's name into a buffer too small for it, NAME_READS times */
static THREAD_FUNC
name_reader(void *arg)
{
	SQLSMALLINT	column = *(SQLSMALLINT *) arg;
	SQLWCHAR	name[8];
	SQLINTEGER	len;
	int		i;

	for (i = 0; i < NAME_READS; i++)
	{
		if (!SQL_SUCCEEDED(SQLGetDescFieldW(ird1, column, SQL_DESC_NAME,
											name, sizeof(name), &len)))
			name_errors++;
	}
	THREAD_RETURN;
}

/*
 * Allocate explicit descriptors on the shared connection and free them
 * again, in batches that grow so that the connection keeps running out of
 * slots while the other threads are freeing theirs.
 */
static THREAD_FUNC
allocator(void *arg)
{
	int		   *errors = (int *) arg;
	SQLHDESC	descs[MAX_DESCS];
	int			batch, i;

	for (batch = 1; batch <= MAX_DESCS; batch++)
	{
		for (i = 0; i < batch; i++)
		{
			if (!SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DESC, conn,
											  &descs[i])))
			{
				descs[i] = SQL_NULL_HDESC;
				(*errors)++;
			}
		}
		for (i = 0; i < batch; i++)
		{
			if (SQL_NULL_HDESC != descs[i] &&
				!SQL_SUCCEEDED(SQLFreeHandle(SQL_HANDLE_DESC, descs[i])))
				(*errors)++;
		}
	}
	THREAD_RETURN;
}

static SQLHDESC
get_ard(HSTMT hstmt)
{
	SQLHDESC	ard;
	SQLRETURN	rc;

	rc = SQLGetStmtAttr(hstmt, SQL_ATTR_APP_ROW_DESC, &ard, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt);
	return ard;
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	thread_t	t1, t2;
	thread_t	allocators[ALLOCATORS];
	int			alloc_errors[ALLOCATORS];
	int			forward = 1, backward = 0;
	SQLSMALLINT	first = 1, second = 2;
	int			i, errors;

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt1);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt3);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	ard1 = get_ard(hstmt1);
	ard2 = get_ard(hstmt2);
	ard3 = get_ard(hstmt3);

	/* fetch on one thread, rebind the same statement's ARD on another */
	rc = SQLBindCol(hstmt1, 1, SQL_C_LONG, &fetch_buf, sizeof(fetch_buf), &fetch_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt1);
	start_thread(&t2, binder, NULL);
	start_thread(&t1, fetcher, NULL);
	join_thread(t1);
	join_thread(t2);
	printf("fetch while rebinding: %d of %d rows, %d descriptor errors\n",
		   rows_fetched, QUERIES * ROWS, binder_errors);

	/* copy between two statements' ARDs in both directions at once */
	rc = SQLBindCol(hstmt2, 1, SQL_C_LONG, &fetch_buf, sizeof(fetch_buf), &fetch_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt2);
	rc = SQLBindCol(hstmt3, 1, SQL_C_LONG, &binder_buf, sizeof(binder_buf), &binder_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt3);
	start_thread(&t1, copier, &forward);
	start_thread(&t2, copier, &backward);
	join_thread(t1);
	join_thread(t2);
	printf("copies in both directions: %d errors\n", copy_errors);

	/* read two names that don't fit the buffer from one IRD at once */
	rc = SQLExecDirect(hstmt1, (SQLCHAR *)
					   "SELECT 1 AS first_long_column_name, "
					   "2 AS second_long_column_name", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt1);
	rc = SQLGetStmtAttr(hstmt1, SQL_ATTR_IMP_ROW_DESC, &ird1, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt1);
	start_thread(&t1, name_reader, &first);
	start_thread(&t2, name_reader, &second);
	join_thread(t1);
	join_thread(t2);
	printf("truncated names on two threads: %d errors\n", name_errors);
	rc = SQLFreeStmt(hstmt1, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt1);

	/* allocate and free explicit descriptors on several threads at once */
	for (i = 0; i < ALLOCATORS; i++)
	{
		alloc_errors[i] = 0;
		start_thread(&allocators[i], allocator, &alloc_errors[i]);
	}
	for (i = 0, errors = 0; i < ALLOCATORS; i++)
	{
		join_thread(allocators[i]);
		errors += alloc_errors[i];
	}
	printf("explicit descriptors on %d threads: %d errors\n", ALLOCATORS,
		   errors);

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt3);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt1);
	test_disconnect();

	return 0;
}
