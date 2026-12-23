/*
 * Test that the result set of SQLSpecialColumns has the column types ODBC
 * defines, for SQL_ROWVER and for SQL_BEST_ROWID.
 *
 * DECIMAL_DIGITS and PSEUDO_COLUMN are Smallint. An application that binds
 * SQLSMALLINT variables to them as SQL_C_DEFAULT must get two bytes stored
 * into each, so the fields next to them must keep their values.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

typedef struct
{
	SQLSMALLINT		decimal_digits;		/* column 7 */
	SQLUSMALLINT	canary_after_digits;
	SQLSMALLINT		pseudo_column;		/* column 8 */
	SQLUSMALLINT	canary_after_pseudo;
} SpecialColumnRow;

static void
exec(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
fetch_special_column(HSTMT hstmt, SQLUSMALLINT identifier_type,
					 const char *label)
{
	SQLRETURN	rc;
	SpecialColumnRow row = {0, 0x5a5a, 0, 0x5a5a};
	char		column_name[129];
	SQLLEN		name_ind, digits_ind, pseudo_ind;

	rc = SQLSpecialColumns(hstmt, identifier_type,
						   NULL, 0,
						   (SQLCHAR *) "public", SQL_NTS,
						   (SQLCHAR *) "specialcolumns_accounts", SQL_NTS,
						   SQL_SCOPE_SESSION, SQL_NULLABLE);
	CHECK_STMT_RESULT(rc, "SQLSpecialColumns failed", hstmt);

	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, column_name, sizeof(column_name),
					&name_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	/*
	 * BufferLength 0, which ODBC allows for a fixed-length C type, so the
	 * driver cannot tell from it that a wider type does not fit.
	 */
	rc = SQLBindCol(hstmt, 7, SQL_C_DEFAULT, &row.decimal_digits, 0,
					&digits_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 8, SQL_C_DEFAULT, &row.pseudo_column, 0,
					&pseudo_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	printf("%s: column %s, DECIMAL_DIGITS %d, PSEUDO_COLUMN %d\n",
		   label, column_name, row.decimal_digits, row.pseudo_column);
	printf("%s: after DECIMAL_DIGITS 0x%04x, after PSEUDO_COLUMN 0x%04x\n",
		   label, row.canary_after_digits, row.canary_after_pseudo);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec(hstmt, "DROP TABLE IF EXISTS public.specialcolumns_accounts");
	exec(hstmt, "CREATE TABLE public.specialcolumns_accounts "
		 "(id numeric(10,2) PRIMARY KEY)");

	fetch_special_column(hstmt, SQL_ROWVER, "SQL_ROWVER");
	fetch_special_column(hstmt, SQL_BEST_ROWID, "SQL_BEST_ROWID");

	/* The key column is described like SQLColumns describes it */
	printf("Check for SQLSpecialColumns numeric primary key\n");
	rc = SQLSpecialColumns(hstmt, SQL_BEST_ROWID,
						   NULL, 0,
						   (SQLCHAR *) "public", SQL_NTS,
						   (SQLCHAR *) "specialcolumns_accounts", SQL_NTS,
						   SQL_SCOPE_SESSION, SQL_NULLABLE);
	CHECK_STMT_RESULT(rc, "SQLSpecialColumns failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	exec(hstmt, "DROP TABLE public.specialcolumns_accounts");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	test_disconnect();
	return 0;
}
