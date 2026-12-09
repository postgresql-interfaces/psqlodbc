/*
 * Test executing a statement that begins with INSERT and ends before it
 * names a table, while every row of the parameter array is marked
 * SQL_PARAM_IGNORE. The driver sends no statement to the server, so the
 * call succeeds and the driver looks in the statement text for the table
 * inserted into, which it remembers for @@identity.
 *
 * The character after INSERT must be tested before the scan moves past it.
 * For the bare word INSERT it is the terminating NUL, and stepping over it
 * reads past the driver's copy of the text. That read changes no output an
 * application sees, so the test catches it only when it runs under a memory
 * checker such as valgrind or AddressSanitizer.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLUSMALLINT param_operations[2] = { SQL_PARAM_IGNORE, SQL_PARAM_IGNORE };
	static const char *statements[] = {
		"insert",
		" INSERT",
		"insert ",
		"insert into",
		"insert into "
	};
	int			i;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "SQLAllocHandle failed", conn);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER) 2, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr SQL_ATTR_PARAMSET_SIZE failed",
					  hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAM_OPERATION_PTR,
						param_operations, 0);
	CHECK_STMT_RESULT(rc,
					  "SQLSetStmtAttr SQL_ATTR_PARAM_OPERATION_PTR failed",
					  hstmt);

	for (i = 0; i < sizeof(statements) / sizeof(statements[0]); i++)
	{
		rc = SQLExecDirect(hstmt, (SQLCHAR *) statements[i], SQL_NTS);
		CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
		printf("\"%s\": SQLExecDirect succeeded\n", statements[i]);
	}

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
