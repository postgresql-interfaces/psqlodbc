/*
 * Test SQL_DESC_LITERAL_PREFIX and SQL_DESC_LITERAL_SUFFIX of result columns.
 *
 * Both fields are strings. For a column of a numeric type, which has no
 * literal prefix or suffix, SQLColAttribute and SQLGetDescField must return
 * an empty string. The buffer holds a marker before each call, so a call that
 * does not write it shows the marker.
 */

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static const struct
{
	SQLSMALLINT	field;
	const char *name;
} string_fields[] =
{
	{ SQL_DESC_LITERAL_PREFIX, "SQL_DESC_LITERAL_PREFIX" },
	{ SQL_DESC_LITERAL_SUFFIX, "SQL_DESC_LITERAL_SUFFIX" },
};

int main(int argc, char **argv)
{
	int rc;
	HSTMT hstmt = SQL_NULL_HSTMT;
	SQLHDESC ird;
	SQLUSMALLINT col;
	SQLSMALLINT numcols;
	int i;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT 'abc'::text AS textcol, 42::int4 AS int4col, "
		"42::int8 AS int8col, 4.2::numeric(5,1) AS numericcol, "
		"4.2::float8 AS float8col, '2024-01-01'::date AS datecol",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	rc = SQLNumResultCols(hstmt, &numcols);
	CHECK_STMT_RESULT(rc, "SQLNumResultCols failed", hstmt);

	rc = SQLGetStmtAttr(hstmt, SQL_ATTR_IMP_ROW_DESC, &ird, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt);

	for (col = 1; col <= numcols; col++)
	{
		char label[64];

		rc = SQLColAttribute(hstmt, col, SQL_DESC_LABEL, label,
							 sizeof(label), NULL, NULL);
		CHECK_STMT_RESULT(rc, "SQLColAttribute failed", hstmt);
		printf("\n-- Column %d: %s --\n", col, label);

		for (i = 0; i < sizeof(string_fields) / sizeof(string_fields[0]);
			 i++)
		{
			char buffer[64];
			SQLSMALLINT len;
			SQLINTEGER desclen;

			strcpy(buffer, "(buffer not written)");
			len = -1;
			rc = SQLColAttribute(hstmt, col, string_fields[i].field, buffer,
								 sizeof(buffer), &len, NULL);
			CHECK_STMT_RESULT(rc, "SQLColAttribute failed", hstmt);
			printf("SQLColAttribute %s: \"%s\" (length %d)\n",
				   string_fields[i].name, buffer, (int) len);

			strcpy(buffer, "(buffer not written)");
			desclen = -1;
			rc = SQLGetDescField(ird, col, string_fields[i].field, buffer,
								 sizeof(buffer), &desclen);
			if (!SQL_SUCCEEDED(rc))
			{
				print_diag("SQLGetDescField failed", SQL_HANDLE_DESC, ird);
				exit(1);
			}
			printf("SQLGetDescField %s: \"%s\" (length %d)\n",
				   string_fields[i].name, buffer, (int) desclen);
		}
	}

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* Clean up */
	test_disconnect();

	return 0;
}
