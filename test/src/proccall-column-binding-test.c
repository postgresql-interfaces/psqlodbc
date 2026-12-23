/*
 * A procedure call with an output parameter must not store anything into
 * the column bindings or the bookmark binding of the statement.
 *
 * The driver reads the output parameters from the row the call returns,
 * but the application does not fetch from the call, and its bindings may
 * be left from an earlier query on the same handle: SQLFreeStmt(SQL_CLOSE)
 * keeps them. Here the call returns a uuid, and the column bound as
 * SQL_C_DEFAULT is an SQLINTEGER bound for the earlier query.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static int
untouched(const void *buf, size_t len)
{
	const unsigned char *p = buf;
	size_t		i;

	for (i = 0; i < len; i++)
		if (p[i] != 0x5a)
			return 0;
	return 1;
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		id_ind;
	SQLINTEGER	bookmark;
	SQLLEN		bookmark_ind;
	SQLGUID		ref;
	SQLLEN		ref_ind;
	struct
	{
		SQLINTEGER	id;
		unsigned char guard[12];
	}			row;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE OR REPLACE FUNCTION proccall_colbind_func() RETURNS uuid AS $$ "
		"SELECT '41414141-4242-4343-4444-454546464747'::uuid $$ LANGUAGE SQL",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE FUNCTION failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* 1. Run a query with a bound column and a bound bookmark. */
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, SQL_IS_UINTEGER);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_USE_BOOKMARKS,
						(SQLPOINTER) SQL_UB_VARIABLE, SQL_IS_UINTEGER);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	/*
	 * SQL_C_VARBOOKMARK, because the Windows driver manager refuses
	 * SQL_C_BOOKMARK from an ODBC 3 application with HY003.
	 */
	rc = SQLBindCol(hstmt, 0, SQL_C_VARBOOKMARK, &bookmark, sizeof(bookmark),
					&bookmark_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	/*
	 * BufferLength 0, which ODBC allows for a fixed-length C type. The
	 * test does not describe the column with SQLDescribeCol, so the driver
	 * cannot tell the buffer's size from a described type either.
	 */
	rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, &row.id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id FROM testtab1 ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	while (SQL_SUCCEEDED(rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0)))
		printf("id %d, bookmark %d\n", (int) row.id, (int) bookmark);
	if (rc != SQL_NO_DATA)
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);

	/* 2. Close the cursor. The bindings stay in effect. */
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* 3. Call a function through an output parameter on the same handle. */
	memset(&row, 0x5a, sizeof(row));
	memset(&bookmark, 0x5a, sizeof(bookmark));
	memset(&ref, 0, sizeof(ref));
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_OUTPUT, SQL_C_GUID, SQL_GUID,
						  0, 0, &ref, sizeof(ref), &ref_ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"{? = call proccall_colbind_func()}", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	printf("output parameter %08lx-%04x-%04x (ind %d)\n",
		   (unsigned long) ref.Data1, ref.Data2, ref.Data3, (int) ref_ind);
	printf("column buffer: %s\n",
		   untouched(&row.id, sizeof(row.id)) ? "untouched" : "overwritten");
	printf("bytes after the column buffer: %s\n",
		   untouched(row.guard, sizeof(row.guard)) ?
		   "untouched" : "overwritten");
	printf("bookmark buffer: %s\n",
		   untouched(&bookmark, sizeof(bookmark)) ?
		   "untouched" : "overwritten");

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"DROP FUNCTION proccall_colbind_func()", SQL_NTS);
	CHECK_STMT_RESULT(rc, "DROP FUNCTION failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);

	test_disconnect();
	return 0;
}
