/*
 * Test the catalog functions on names that take more bytes in the client
 * encoding than the server's limit for a name.
 *
 * The server keeps the first 63 bytes of a name, counted in the encoding
 * of the database. The driver holds names in the client encoding, which
 * is UTF-8 in the Unicode driver, and a name from a database with a
 * single-byte encoding can take several times as many bytes there. A
 * buffer of 64 bytes cuts such a name, and the name it is cut to can be
 * the name of another schema, whose tables the driver then reports on.
 *
 * The test creates a LATIN9 database with a schema named with 41 letters
 * e acute, 82 bytes in UTF-8, and a schema named with the first 32 of
 * them, 64 bytes in UTF-8. Both have the same tables. SQLForeignKeys,
 * SQLPrimaryKeys and SQLStatistics are asked about the first schema and
 * must return its name. A schema name longer than any that the server can
 * keep must be refused and not cut.
 *
 * The first schema also has a table and a column named with 63 euro
 * signs, the longest name in that database and 189 bytes in UTF-8, which
 * SQLTables and SQLColumns must return whole.
 *
 * The names are passed and read as SQLWCHAR, so that they don't depend on
 * the locale, and the calls must go to the Unicode driver as they are.
 * The test is skipped with the ANSI driver, and where the server can't
 * create the database.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define LATIN9_DB	"psqlodbc_long_schema"
#define CONNECT_PARAMS \
	"Database=" LATIN9_DB ";ConnSettings=set+client_encoding+to+UTF8"

#define E_ACUTE		0x00e9
#define EURO_SIGN	0x20ac
#define LONG_CHARS	41
#define SHORT_CHARS 32
#define LONGEST_CHARS 63
/*
 * The longest schema name, in bytes, that SQLForeignKeys and SQLStatistics
 * take. A name of the database takes at most 4 * 63 = 252 bytes in UTF-8,
 * and the driver's buffer holds one byte more. A longer name fails with
 * HY090.
 */
#define LONGEST_SCHEMA_BYTES 253

static SQLWCHAR long_schema[LONG_CHARS + 1];
static SQLWCHAR short_schema[SHORT_CHARS + 1];
static SQLWCHAR longest_name[LONGEST_CHARS + 1];
static SQLWCHAR ascii_schema[LONGEST_SCHEMA_BYTES + 2];

static void
fill(SQLWCHAR *w, SQLWCHAR c, int n)
{
	int			i;

	for (i = 0; i < n; i++)
		w[i] = c;
	w[n] = 0;
}

/* Copy the ASCII string s to w and return the end of the copy */
static SQLWCHAR *
append_ascii(SQLWCHAR *w, const char *s)
{
	while (*s)
		*w++ = (unsigned char) *s++;
	*w = 0;
	return w;
}

/* Copy the name s to w in double quotes and return the end of the copy */
static SQLWCHAR *
append_name(SQLWCHAR *w, const SQLWCHAR *s)
{
	*w++ = '"';
	while (*s)
		*w++ = *s++;
	*w++ = '"';
	*w = 0;
	return w;
}

static BOOL
wide_equal(const SQLWCHAR *a, const SQLWCHAR *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

/* Run sql on a connection to the default test database */
static BOOL
exec_on_default_db(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();
	return SQL_SUCCEEDED(rc);
}

static void
exec_wide(HSTMT hstmt, SQLWCHAR *sql, char *what)
{
	SQLRETURN	rc = SQLExecDirectW(hstmt, sql, SQL_NTS);

	CHECK_STMT_RESULT(rc, what, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

/* Create a schema with the tables that the key functions report on */
static void
create_schema(HSTMT hstmt, const SQLWCHAR *schema)
{
	SQLWCHAR	sql[256];
	SQLWCHAR   *w = sql;

	w = append_ascii(w, "CREATE SCHEMA ");
	w = append_name(w, schema);
	append_ascii(w, " CREATE TABLE fk_parent (id int4 PRIMARY KEY)"
				 " CREATE TABLE fk_child (parent_id int4"
				 " REFERENCES fk_parent)");
	exec_wide(hstmt, sql, "CREATE SCHEMA failed");
}

/* Create the table with the longest name and a column named likewise */
static void
create_longest_table(HSTMT hstmt, const SQLWCHAR *schema)
{
	SQLWCHAR	sql[256];
	SQLWCHAR   *w = sql;

	w = append_ascii(w, "CREATE TABLE ");
	w = append_name(w, schema);
	w = append_ascii(w, ".");
	w = append_name(w, longest_name);
	w = append_ascii(w, " (");
	w = append_name(w, longest_name);
	append_ascii(w, " int4)");
	exec_wide(hstmt, sql, "CREATE TABLE failed");
}

/* Read the name in column col and tell which of the long names it is */
static const char *
long_name_in_column(HSTMT hstmt, SQLUSMALLINT col)
{
	SQLWCHAR	name[256];
	SQLLEN		ind;
	SQLRETURN	rc;

	rc = SQLGetData(hstmt, col, SQL_C_WCHAR, name, sizeof(name), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	if (ind == SQL_NULL_DATA)
		return "NULL";
	if (wide_equal(name, long_schema))
		return "the schema asked for";
	if (wide_equal(name, short_schema))
		return "the schema with the shorter name";
	if (wide_equal(name, longest_name))
		return "the longest name";
	return "something else";
}

/* Read the string in column col into buf, which holds 64 bytes */
static void
get_name(HSTMT hstmt, SQLUSMALLINT col, char *buf)
{
	SQLLEN		ind;
	SQLRETURN	rc;

	rc = SQLGetData(hstmt, col, SQL_C_CHAR, buf, 64, &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
}

/*
 * Print what the call was and, if rc is an error, the error. Return TRUE
 * if there is a result to read.
 */
static BOOL
have_result(HSTMT hstmt, SQLRETURN rc, const char *what)
{
	printf("\n%s\n", what);
	if (SQL_SUCCEEDED(rc))
		return TRUE;
	print_diag("failed", SQL_HANDLE_STMT, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
	return FALSE;
}

static void
print_foreign_keys(HSTMT hstmt, SQLRETURN rc, const char *what)
{
	const char *pkschema, *fkschema;
	char		pktable[64], pkcolumn[64], fktable[64], fkcolumn[64];
	int			rows = 0;

	if (!have_result(hstmt, rc, what))
		return;
	while (SQL_SUCCEEDED(SQLFetch(hstmt)))
	{
		pkschema = long_name_in_column(hstmt, 2);
		get_name(hstmt, 3, pktable);
		get_name(hstmt, 4, pkcolumn);
		fkschema = long_name_in_column(hstmt, 6);
		get_name(hstmt, 7, fktable);
		get_name(hstmt, 8, fkcolumn);
		printf("%s.%s in %s references %s.%s in %s\n",
			   fktable, fkcolumn, fkschema, pktable, pkcolumn, pkschema);
		rows++;
	}
	printf("%d rows\n", rows);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

/*
 * Print the schema in column 2 and the table in column 3 of each row of a
 * result. If longcol is not 0, the table and that column have one of the
 * long names.
 */
static void
print_rows(HSTMT hstmt, SQLRETURN rc, const char *what, SQLUSMALLINT longcol)
{
	const char *schema;
	char		table[64];
	int			rows = 0;

	if (!have_result(hstmt, rc, what))
		return;
	while (SQL_SUCCEEDED(SQLFetch(hstmt)))
	{
		schema = long_name_in_column(hstmt, 2);
		if (longcol == 0)
		{
			get_name(hstmt, 3, table);
			printf("%s in %s\n", table, schema);
		}
		else
		{
			const char *name = long_name_in_column(hstmt, 3);

			printf("table: %s, in %s", name, schema);
			if (longcol != 3)
				printf(", column %d: %s", longcol,
					   long_name_in_column(hstmt, longcol));
			printf("\n");
		}
		rows++;
	}
	printf("%d rows\n", rows);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLWCHAR	parent[16], child[16];
	int			len;

	if (IsAnsi())
	{
		printf("Skipped, the calls must reach the Unicode driver\n");
		return 0;
	}

	fill(long_schema, E_ACUTE, LONG_CHARS);
	fill(short_schema, E_ACUTE, SHORT_CHARS);
	fill(longest_name, EURO_SIGN, LONGEST_CHARS);
	append_ascii(parent, "fk_parent");
	append_ascii(child, "fk_child");

	exec_on_default_db("DROP DATABASE IF EXISTS " LATIN9_DB);
	if (!exec_on_default_db("CREATE DATABASE " LATIN9_DB " ENCODING 'LATIN9' "
							"LC_COLLATE 'C' LC_CTYPE 'C' TEMPLATE template0"))
	{
		printf("Skipped, the server can't create the test database\n");
		return 0;
	}

	test_connect_ext(CONNECT_PARAMS);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	create_schema(hstmt, long_schema);
	create_schema(hstmt, short_schema);
	create_longest_table(hstmt, long_schema);

	rc = SQLForeignKeysW(hstmt, NULL, 0, NULL, 0, NULL, 0,
						 NULL, 0, long_schema, SQL_NTS, child, SQL_NTS);
	print_foreign_keys(hstmt, rc, "SQLForeignKeys of the foreign key table");

	rc = SQLForeignKeysW(hstmt, NULL, 0, long_schema, SQL_NTS, parent, SQL_NTS,
						 NULL, 0, NULL, 0, NULL, 0);
	print_foreign_keys(hstmt, rc, "SQLForeignKeys of the primary key table");

	rc = SQLPrimaryKeysW(hstmt, NULL, 0, long_schema, SQL_NTS, parent, SQL_NTS);
	print_rows(hstmt, rc, "SQLPrimaryKeys", 0);

	rc = SQLStatisticsW(hstmt, NULL, 0, long_schema, SQL_NTS, parent, SQL_NTS,
						SQL_INDEX_UNIQUE, SQL_QUICK);
	print_rows(hstmt, rc, "SQLStatistics", 0);

	rc = SQLTablesW(hstmt, NULL, 0, long_schema, SQL_NTS,
					longest_name, SQL_NTS, NULL, 0);
	print_rows(hstmt, rc, "SQLTables", 3);

	rc = SQLColumnsW(hstmt, NULL, 0, long_schema, SQL_NTS,
					 longest_name, SQL_NTS, NULL, 0);
	print_rows(hstmt, rc, "SQLColumns", 4);

	for (len = LONGEST_SCHEMA_BYTES; len <= LONGEST_SCHEMA_BYTES + 1; len++)
	{
		fill(ascii_schema, 'x', len);
		printf("\nWith a schema name of %d bytes\n", len);
		rc = SQLForeignKeysW(hstmt, NULL, 0, NULL, 0, NULL, 0,
							 NULL, 0, ascii_schema, SQL_NTS, child, SQL_NTS);
		print_foreign_keys(hstmt, rc,
						   "SQLForeignKeys of the foreign key table");

		rc = SQLForeignKeysW(hstmt, NULL, 0, ascii_schema, SQL_NTS,
							 parent, SQL_NTS, NULL, 0, NULL, 0, NULL, 0);
		print_foreign_keys(hstmt, rc,
						   "SQLForeignKeys of the primary key table");

		rc = SQLStatisticsW(hstmt, NULL, 0, ascii_schema, SQL_NTS,
							parent, SQL_NTS, SQL_INDEX_UNIQUE, SQL_QUICK);
		print_rows(hstmt, rc, "SQLStatistics", 0);
	}

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();

	exec_on_default_db("DROP DATABASE " LATIN9_DB);
	return 0;
}
