/*
 * Test giving up a large object in the middle of sending it as a
 * data-at-execution parameter, with SQLCancel or because SQLPutData fails.
 *
 * The first SQLPutData creates the large object, and in autocommit mode
 * the driver begins a transaction of its own for that. When the upload is
 * given up, the driver must end that transaction and remove the unfinished
 * large object. Otherwise what other statements do afterwards stays
 * uncommitted, although the connection is in autocommit mode, and the next
 * execution of the statement closes a large object descriptor it doesn't
 * have.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static void
exec_direct(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

static int
query_int(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLINTEGER	value = -1;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_SLONG, &value, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);

	return (int) value;
}

/* The number of large objects in the database */
static int
count_large_objects(void)
{
	return query_int("SELECT count(*) "
					 "FROM pg_catalog.pg_largeobject_metadata");
}

static void
print_docs(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT convert_from(lo_get(body), 'SQL_ASCII') "
					   "FROM lo_cancel_docs ORDER BY 1", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

static HSTMT
prepare_upload(SQLLEN *ind)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLPrepare(hstmt, (SQLCHAR *)
					"INSERT INTO lo_cancel_docs VALUES (?)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	*ind = SQL_DATA_AT_EXEC;
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_BINARY,
						  SQL_LONGVARBINARY, 0, 0, (SQLPOINTER) 1, 0, ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	return hstmt;
}

/* What to do after the pieces of a large object have been sent */
#define UPLOAD_COMPLETE		0
#define UPLOAD_CANCEL		1	/* SQLCancel */
#define UPLOAD_BAD_PIECE	2	/* a SQLPutData that the driver rejects */

/*
 * Execute the statement and send 'pieces' pieces of data for its large
 * object. Then either complete the execution or give it up.
 */
static void
upload(HSTMT hstmt, char *piece, int pieces, int ending)
{
	SQLRETURN	rc;
	SQLPOINTER	param_id = NULL;
	int			i;

	rc = SQLExecute(hstmt);
	if (rc != SQL_NEED_DATA)
	{
		print_diag("SQLExecute did not return SQL_NEED_DATA",
				   SQL_HANDLE_STMT, hstmt);
		exit(1);
	}
	rc = SQLParamData(hstmt, &param_id);
	if (rc != SQL_NEED_DATA)
	{
		print_diag("SQLParamData did not return SQL_NEED_DATA",
				   SQL_HANDLE_STMT, hstmt);
		exit(1);
	}
	for (i = 0; i < pieces; i++)
	{
		rc = SQLPutData(hstmt, piece, strlen(piece));
		CHECK_STMT_RESULT(rc, "SQLPutData failed", hstmt);
	}
	switch (ending)
	{
		case UPLOAD_CANCEL:
			rc = SQLCancel(hstmt);
			CHECK_STMT_RESULT(rc, "SQLCancel failed", hstmt);
			break;
		case UPLOAD_BAD_PIECE:
			/* -7 is none of SQL_NTS, SQL_NULL_DATA, ...: rejected with HY024 */
			rc = SQLPutData(hstmt, piece, -7);
			if (rc != SQL_ERROR)
			{
				print_diag("SQLPutData did not return SQL_ERROR",
						   SQL_HANDLE_STMT, hstmt);
				exit(1);
			}
			break;
		default:
			rc = SQLParamData(hstmt, &param_id);
			CHECK_STMT_RESULT(rc, "SQLParamData failed (final call)", hstmt);
			break;
	}
}

/*
 * Give up an upload in autocommit mode, and record that by calling a
 * function on another statement. The record must be there after the
 * disconnect, whether the upload was given up before or after its first
 * SQLPutData, and no large object may be left behind.
 */
static void
give_up_upload_and_log(int pieces, int ending)
{
	SQLRETURN	rc;
	HSTMT		hstmt;
	SQLLEN		ind;
	SQLUINTEGER	autocommit = 0;
	char		what[50];
	char		sql[150];
	int			large_objects;

	snprintf(what, sizeof(what), "%s after %d pieces",
			 ending == UPLOAD_CANCEL ? "cancel" : "rejected piece", pieces);

	test_connect();
	large_objects = count_large_objects();
	hstmt = prepare_upload(&ind);
	upload(hstmt, "first part of the document", pieces, ending);

	snprintf(sql, sizeof(sql), "SELECT lo_cancel_log('%s')", what);
	exec_direct(sql);

	rc = SQLGetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT, &autocommit, 0, NULL);
	CHECK_CONN_RESULT(rc, "SQLGetConnectAttr failed", conn);
	printf("%s: logged it, autocommit is %s\n",
		   what, autocommit == SQL_AUTOCOMMIT_ON ? "on" : "off");

	/* hstmt is left to SQLDisconnect: freeing it here would commit */
	test_disconnect();

	test_connect();
	snprintf(sql, sizeof(sql),
			 "SELECT count(*) FROM lo_cancel_events WHERE what = '%s'", what);
	printf("rows logged: %d\n", query_int(sql));
	printf("large objects left behind: %d\n",
		   count_large_objects() - large_objects);
	test_disconnect();
}

/*
 * Cancel an upload, and send another large object with the same statement.
 */
static void
cancel_upload_and_reuse(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt;
	SQLLEN		ind;
	int			large_objects;

	test_connect();
	large_objects = count_large_objects();
	hstmt = prepare_upload(&ind);

	printf("reusing the statement in autocommit mode\n");
	upload(hstmt, "AAAA", 1, UPLOAD_CANCEL);
	upload(hstmt, "BBBB", 2, UPLOAD_COMPLETE);
	print_docs();
	printf("large objects created: %d\n",
		   count_large_objects() - large_objects);

	printf("reusing the statement after a rollback in manual-commit mode\n");
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
	upload(hstmt, "CCCC", 1, UPLOAD_CANCEL);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	/* the next transaction has begun when the statement is executed again */
	exec_direct("SELECT lo_cancel_log('in a transaction, after the rollback')");
	upload(hstmt, "DDDD", 2, UPLOAD_COMPLETE);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	printf("committing after a cancel in manual-commit mode\n");
	upload(hstmt, "EEEE", 1, UPLOAD_CANCEL);
	exec_direct("SELECT lo_cancel_log('in a transaction, after the cancel')");
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_ON, SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
	print_docs();
	printf("rows logged in the transactions: %d\n",
		   query_int("SELECT count(*) FROM lo_cancel_events "
					 "WHERE what LIKE 'in a transaction%'"));
	printf("large objects created: %d\n",
		   count_large_objects() - large_objects);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

int
main(int argc, char **argv)
{
	test_connect();
	exec_direct("DROP FUNCTION IF EXISTS lo_cancel_log(text)");
	exec_direct("DROP TABLE IF EXISTS lo_cancel_docs, lo_cancel_events");
	exec_direct("CREATE TABLE lo_cancel_docs (body lo)");
	exec_direct("CREATE TABLE lo_cancel_events (what text)");
	exec_direct("CREATE FUNCTION lo_cancel_log(what text) RETURNS text "
				"LANGUAGE sql AS "
				"'INSERT INTO lo_cancel_events VALUES (what) RETURNING what'");
	test_disconnect();

	give_up_upload_and_log(0, UPLOAD_CANCEL);
	give_up_upload_and_log(1, UPLOAD_CANCEL);
	give_up_upload_and_log(1, UPLOAD_BAD_PIECE);
	cancel_upload_and_reuse();

	/* Clean up */
	exec_direct("SELECT lo_unlink(body) FROM lo_cancel_docs");
	exec_direct("DROP FUNCTION lo_cancel_log(text)");
	exec_direct("DROP TABLE lo_cancel_docs, lo_cancel_events");
	test_disconnect();

	return 0;
}
