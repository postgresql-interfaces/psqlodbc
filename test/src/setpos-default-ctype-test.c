/*
 * SQLSetPos(SQL_UPDATE) and SQLBulkOperations(SQL_ADD) send the bound
 * column buffers as the parameters of an UPDATE or INSERT. A buffer bound
 * with SQL_C_DEFAULT must be read there with the C type the column was
 * described with, which is the one the fetch stores into it. It must be
 * sent as the type that the column has in the result. The driver's
 * cached description of the table must not decide either type. That
 * cache is not refreshed when another connection alters the table: here
 * it says int8 for a column that has become float4. Reading the SQLREAL
 * as an SQLBIGINT would store the four bytes that follow it as well.
 * Sending it as an int8 would lose the fraction, or the server would
 * refuse the value.
 *
 * The other two columns check two more rules: an oid above INT_MAX goes
 * through, and a large object is written from the bytes in the buffer,
 * although a fetch stores its oid there.
 *
 * A money column shows the fault without an ALTER TABLE: it is fetched
 * as an SQLREAL, but its SQL type as a parameter is SQL_FLOAT, whose
 * default C type is an SQLDOUBLE. Saving the fetched value unchanged
 * must store it unchanged. The money update runs with server-side
 * prepare: without it the driver writes the value into the UPDATE with a
 * float8 cast, which the server does not assign to money.
 *
 * A buffer can be bound with SQL_C_DEFAULT and a BufferLength shorter
 * than the C type of the column. The update and the add refuse it with
 * 07006, as the fetch does, whether or not the column was described.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static void
update_money(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		ind = 0;
	struct
	{
		SQLREAL		value;
		SQLINTEGER	next;	/* not bound */
	}			row;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE setpos_default_ctype_money (m money)",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO setpos_default_ctype_money VALUES (2.5)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT m FROM setpos_default_ctype_money", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	row.value = 0;
	row.next = 0x41234567;
	rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, &row.value, sizeof(row.value),
					&ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("money fetched %g, length %ld\n", row.value, (long) ind);
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos UPDATE failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT m::numeric FROM setpos_default_ctype_money", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

static void
short_buffer(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		ind = 0;
	struct
	{
		SQLINTEGER	value;
		SQLINTEGER	next;	/* not bound */
	}			row;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE setpos_default_ctype_short (c int8)",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO setpos_default_ctype_short VALUES (5)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT c FROM setpos_default_ctype_short", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	/* Fetch before binding: the fetch would refuse the short buffer. */
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	row.value = 7;
	row.next = 0x00010203;
	ind = sizeof(row.value);
	rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, &row.value, sizeof(row.value),
					&ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	printf("short buffer SQL_UPDATE %s\n",
		   SQL_SUCCEEDED(rc) ? "succeeded" : "failed");
	if (!SQL_SUCCEEDED(rc))
		print_diag(NULL, SQL_HANDLE_STMT, hstmt);
	rc = SQLBulkOperations(hstmt, SQL_ADD);
	printf("short buffer SQL_ADD %s\n",
		   SQL_SUCCEEDED(rc) ? "succeeded" : "failed");
	if (!SQL_SUCCEEDED(rc))
		print_diag(NULL, SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT c FROM setpos_default_ctype_short", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLHDBC		conn2 = SQL_NULL_HDBC;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;
	SQLCHAR		dsn[1024];
	SQLLEN		sqltype = 0;
	SQLLEN		ind = 0;
	SQLLEN		oidind = 0;
	SQLUINTEGER	oid = 0;
	SQLLEN		loind = 0;
	char		lo[16];
	struct
	{
		SQLREAL		value;
		SQLINTEGER	next;	/* not bound */
	}			row;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* A real table, because the second connection must see it. */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"DROP TABLE IF EXISTS setpos_default_ctype", SQL_NTS);
	CHECK_STMT_RESULT(rc, "DROP TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TABLE setpos_default_ctype (c int8, o oid, l lo)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO setpos_default_ctype VALUES (5, 3000000000, NULL)",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);

	/* 1. Open an updatable cursor once, the driver caches the columns. */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT c, o, l FROM setpos_default_ctype", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* 2. Change the column's type from a second connection. */
	snprintf((char *) dsn, sizeof(dsn), "DSN=%s", get_test_dsn());
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &conn2);
	CHECK_CONN_RESULT(rc, "failed to allocate second connection", conn2);
	rc = SQLDriverConnect(conn2, NULL, dsn, SQL_NTS, NULL, 0, NULL,
						  SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "second SQLDriverConnect failed", conn2);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn2, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn2);
	rc = SQLExecDirect(hstmt2, (SQLCHAR *)
		"ALTER TABLE setpos_default_ctype ALTER COLUMN c TYPE float4",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "ALTER TABLE failed", hstmt2);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	SQLDisconnect(conn2);
	SQLFreeHandle(SQL_HANDLE_DBC, conn2);

	/* 3. Describe the column and bind all of them with SQL_C_DEFAULT. */
	rc = SQLPrepare(hstmt, (SQLCHAR *)
		"SELECT c, o, l FROM setpos_default_ctype", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLColAttribute(hstmt, 1, SQL_DESC_TYPE, NULL, 0, NULL, &sqltype);
	CHECK_STMT_RESULT(rc, "SQLColAttribute failed", hstmt);
	printf("described as %s\n", datatype_str((SQLSMALLINT) sqltype));

	row.value = 0;
	row.next = 0x5a5a5a5a;
	rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, &row.value, sizeof(row.value),
					&ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_DEFAULT, &oid, sizeof(oid), &oidind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 3, SQL_C_DEFAULT, lo, sizeof(lo), &loind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("fetched %g, length %ld and %u, length %ld\n",
		   row.value, (long) ind, (unsigned int) oid, (long) oidind);

	/* 4. Update the row and add another one from the same buffers. */
	row.value = 2.5;
	oid = 3000000001U;
	memcpy(lo, "first", 5);
	loind = 5;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos UPDATE failed", hstmt);

	row.value = 3.5;
	oid = 3000000002U;
	memcpy(lo, "second", 6);
	loind = 6;
	rc = SQLBulkOperations(hstmt, SQL_ADD);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations ADD failed", hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT c, o, convert_from(lo_get(l), 'SQL_ASCII') "
		"FROM setpos_default_ctype ORDER BY c", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"DROP TABLE setpos_default_ctype", SQL_NTS);
	CHECK_STMT_RESULT(rc, "DROP TABLE failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();

	test_connect_ext("UseServerSidePrepare=1");
	update_money();
	short_buffer();
	test_disconnect();
	return 0;
}
