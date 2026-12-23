/*
 * Test which type the driver takes for its large-object type.
 *
 * When it connects, the driver looks for a type named lo. It must take
 * the type that the session itself sees under that name. When the
 * session does not see such a type, the driver may take the type of the
 * lo extension, but only if a superuser or the database owner owns the
 * extension. Any user can create a type named lo in the temporary
 * schema of their own session, and pg_type lists that type for every
 * session of the database. A user who owns a schema can create one
 * there. A domain over a type other than oid is not a large-object
 * type, in any schema.
 *
 * The test stores a text value sent at execution time as
 * SQL_WLONGVARCHAR, a type that the ANSI driver does not map to a server
 * type. When the driver takes a domain over integer for its large-object
 * type, it writes the text into a new large object and stores the
 * object's OID in its place. The Unicode driver knows the server type of
 * SQL_WLONGVARCHAR, so the test connects through the ANSI DSN. Where
 * that DSN does not exist, the test is skipped.
 *
 * The test reads a column whose type is another user's enum named lo and
 * whose value is the OID of a large object. It does the same for an lo
 * extension that another user created. It stores and reads a large
 * object in a column of the lo extension's type, in a schema outside the
 * search_path. Last, it stores a large object while the session's own lo
 * and the lo of another session both exist. The catalog returns the
 * other session's first, because its schema is the older one.
 *
 * The test database has a type named lo, so the test creates a database
 * of its own. It is skipped where the server refuses to create one.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define TEST_DB "psqlodbc_lo_type_lookup"
#define TEST_ROLE "psqlodbc_lo_type_lookup_creator"

static char ansi_dsn[256];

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

/* Run sql on the connection that test_connect_ext() made */
static void
exec_sql(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, (char *) sql, hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/*
 * Make a new connection through the ANSI DSN and allocate a statement.
 * Return FALSE if the DSN does not exist.
 */
static BOOL
connect_ansi(const char *label, const char *extra, SQLHENV *henv,
			 SQLHDBC *hdbc, HSTMT *hstmt)
{
	SQLRETURN	rc;
	char		connstr[512];

	snprintf(connstr, sizeof(connstr), "DSN=%s;Database=" TEST_DB ";%s",
			 ansi_dsn, extra);
	SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, henv);
	SQLSetEnvAttr(*henv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER) SQL_OV_ODBC3, 0);
	SQLAllocHandle(SQL_HANDLE_DBC, *henv, hdbc);
	rc = SQLDriverConnect(*hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	if (!SQL_SUCCEEDED(rc))
	{
		SQLCHAR		sqlstate[6] = "";

		SQLGetDiagRec(SQL_HANDLE_DBC, *hdbc, 1, sqlstate, NULL, NULL, 0, NULL);
		if (strcmp((char *) sqlstate, "IM002") != 0)
		{
			print_diag("SQLDriverConnect failed", SQL_HANDLE_DBC, *hdbc);
			exit(1);
		}
		SQLFreeHandle(SQL_HANDLE_DBC, *hdbc);
		SQLFreeHandle(SQL_HANDLE_ENV, *henv);
		return FALSE;
	}
	rc = SQLAllocHandle(SQL_HANDLE_STMT, *hdbc, hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", *hdbc);
	printf("\n%s\n", label);
	return TRUE;
}

static void
disconnect_ansi(SQLHENV henv, SQLHDBC hdbc, HSTMT hstmt)
{
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	SQLDisconnect(hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
	SQLFreeHandle(SQL_HANDLE_ENV, henv);
}

/*
 * On a new connection, store a note whose text is sent at execution time
 * in two pieces. Then print what the table holds, and the number of large
 * objects in the database.
 */
static BOOL
store_note(const char *label)
{
	SQLRETURN	rc;
	SQLHENV		henv = SQL_NULL_HENV;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		cbBody = SQL_DATA_AT_EXEC;
	SQLPOINTER	token;

	if (!connect_ansi(label, "", &henv, &hdbc, &hstmt))
		return FALSE;

	rc = SQLPrepare(hstmt,
					(SQLCHAR *) "INSERT INTO notes (body) VALUES (?)",
					SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR,
						  SQL_WLONGVARCHAR, 4000, 0, (SQLPOINTER) 1, 0,
						  &cbBody);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	rc = SQLExecute(hstmt);
	if (SQL_NEED_DATA == rc)
		rc = SQLParamData(hstmt, &token);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("the statement did not ask for the data",
				   SQL_HANDLE_STMT, hstmt);
		exit(1);
	}
	rc = SQLPutData(hstmt, "Meeting moved to ", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPutData failed", hstmt);
	rc = SQLPutData(hstmt, "Friday 10:00", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPutData failed", hstmt);
	rc = SQLParamData(hstmt, &token);
	CHECK_STMT_RESULT(rc, "SQLParamData failed", hstmt);
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT body AS stored,"
					   " (SELECT count(*) FROM pg_largeobject_metadata)"
					   " AS large_objects"
					   " FROM notes ORDER BY id DESC LIMIT 1", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result_with_column_names(hstmt);

	disconnect_ansi(henv, hdbc, hstmt);
	return TRUE;
}

/*
 * On a new connection with the options 'extra', store a large object in
 * 'table' and read it back. The session that main() opens with
 * test_connect_ext() has a pg_temp.lo all the time.
 */
static void
store_file(const char *label, const char *table, const char *extra)
{
	SQLRETURN	rc;
	SQLHENV		henv = SQL_NULL_HENV;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		content[] = "kept in a large object";
	SQLLEN		cbContent = sizeof(content);	/* with the terminator */
	char		buf[100];
	char		sql[100];
	SQLLEN		ind;

	if (!connect_ansi(label, extra, &henv, &hdbc, &hstmt))
		return;

	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_BINARY,
						  SQL_LONGVARBINARY, 200, 0, content, 0, &cbContent);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	snprintf(sql, sizeof(sql), "INSERT INTO %s (content) VALUES (?)", table);
	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	snprintf(sql, sizeof(sql), "SELECT content FROM %s", table);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_BINARY, buf, sizeof(buf), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	printf("read back: %s\n", buf);

	disconnect_ansi(henv, hdbc, hstmt);
}

/*
 * On a new connection, read the column note of 'table' as 'ctype'. The
 * type of the column is another user's type named lo, outside the
 * search_path. The value of the column is the oid of a large object.
 * The driver must return that value, not the data of the large object.
 */
static void
read_note(const char *label, const char *table, SQLSMALLINT ctype)
{
	SQLRETURN	rc;
	SQLHENV		henv = SQL_NULL_HENV;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		buf[100] = "";
	char		stored[100];
	char		sql[100];
	SQLLEN		ind;

	if (!connect_ansi(label, "", &henv, &hdbc, &hstmt))
		return;
	snprintf(sql, sizeof(sql), "SELECT note, note::text FROM %s", table);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	/*
	 * A large object is returned as hexadecimal text for SQL_C_CHAR.
	 * SQL_C_BINARY data comes without a terminator. buf starts as zeros
	 * and its last byte is not passed to the driver, so strcmp() finds
	 * a terminator.
	 */
	rc = SQLGetData(hstmt, 1, ctype, buf, sizeof(buf) - 1, &ind);
	if (!SQL_SUCCEEDED(rc))
	{
		SQLCHAR		sqlstate[6] = "";

		/* The driver does not convert an oid to SQL_C_BINARY */
		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, sqlstate, NULL, NULL, 0,
					  NULL);
		printf("read back: refused with %s\n", sqlstate);
		disconnect_ansi(henv, hdbc, hstmt);
		return;
	}
	rc = SQLGetData(hstmt, 2, SQL_C_CHAR, stored, sizeof(stored), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	if (strcmp(buf, stored) == 0)
		printf("read back: the value stored\n");
	else
		printf("read back: other data, %s\n", buf);
	disconnect_ansi(henv, hdbc, hstmt);
}

/* Read a column of another user's enum named lo */
static void
read_planted_lo(const char *label)
{
	exec_sql("CREATE SCHEMA lo_other");
	exec_sql("DO $$ DECLARE o oid := lo_from_bytea(0, 'not to be read');"
			 " BEGIN"
			 " EXECUTE format('CREATE TYPE lo_other.lo AS ENUM (%L)', o);"
			 " EXECUTE format('CREATE TABLE lo_other.notes AS"
			 " SELECT %L::lo_other.lo AS note', o);"
			 " END $$");
	read_note(label, "lo_other.notes", SQL_C_CHAR);
	exec_sql("DROP SCHEMA lo_other CASCADE");
}

/*
 * Read a column of the lo extension's type, where a role that is neither
 * a superuser nor the database owner created the extension in a schema
 * of its own. A trusted extension needs only CREATE on the database.
 * The server describes a column of a domain over oid as oid, which the
 * driver reads as a large object only for SQL_C_BINARY.
 */
static void
read_untrusted_ext_lo(const char *label)
{
	exec_sql("GRANT CREATE ON DATABASE " TEST_DB " TO " TEST_ROLE);
	exec_sql("SET ROLE " TEST_ROLE);
	exec_sql("CREATE SCHEMA lo_creator");
	exec_sql("CREATE EXTENSION lo SCHEMA lo_creator");
	exec_sql("CREATE TABLE lo_creator.notes AS SELECT"
			 " lo_from_bytea(0, 'not to be read')::lo_creator.lo AS note");
	exec_sql("RESET ROLE");
	read_note(label, "lo_creator.notes", SQL_C_BINARY);
	exec_sql("DROP SCHEMA lo_creator CASCADE");
}

/* Is there a row for sql on the connection that test_connect_ext() made? */
static BOOL
has_row(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, (char *) sql, hstmt);
	rc = SQLFetch(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	return SQL_SUCCEEDED(rc);
}

int
main(int argc, char **argv)
{
	/* the ANSI DSN of the test setup has the Unicode DSN's name plus _ansi */
	if (IsAnsi())
		snprintf(ansi_dsn, sizeof(ansi_dsn), "%s", get_test_dsn());
	else
		snprintf(ansi_dsn, sizeof(ansi_dsn), "%s_ansi", get_test_dsn());

	exec_on_default_db("DROP DATABASE IF EXISTS " TEST_DB);
	exec_on_default_db("DROP ROLE IF EXISTS " TEST_ROLE);
	if (!exec_on_default_db("CREATE DATABASE " TEST_DB))
	{
		printf("Skipped, the server can't create the test database\n");
		return 0;
	}
	exec_on_default_db("CREATE ROLE " TEST_ROLE);

	/*
	 * This session creates the types and tables of the test. It stays
	 * open while connect_ansi() makes the connections that are tested.
	 */
	test_connect_ext("Database=" TEST_DB);
	exec_sql("CREATE TABLE notes (id serial PRIMARY KEY, body text)");

	if (!store_note("no type named lo"))
		printf("Skipped, there is no ANSI DSN\n");
	else
	{
		exec_sql("CREATE DOMAIN pg_temp.lo AS integer");
		store_note("lo in the temporary schema of another session");

		exec_sql("CREATE DOMAIN public.lo AS integer");
		store_note("lo in the search_path, a domain over integer");
		exec_sql("DROP DOMAIN public.lo");

		read_planted_lo("lo outside the search_path, an enum");

		/*
		 * The store_file() call for lo_ext.ext_files uses SQLPrepare and
		 * UseServerSidePrepare=1. With SQLExecDirect, or with
		 * UseServerSidePrepare=0, the driver writes the large object's
		 * oid into the statement with a ::lo cast. The search_path does
		 * not include lo_ext, so the server does not find a type named
		 * lo and the statement fails.
		 */
		if (has_row("SELECT 1 FROM pg_available_extensions"
					" WHERE name = 'lo'"))
		{
			/* lo is a trusted extension from PostgreSQL 13 on */
			if (has_row("SELECT 1 WHERE current_setting("
						"'server_version_num')::int >= 130000"))
				read_untrusted_ext_lo("lo of the lo extension, created"
									  " by a user who is not the owner");
			else
				printf("\nSkipped, the lo extension is not trusted\n");

			exec_sql("CREATE SCHEMA lo_ext");
			exec_sql("CREATE EXTENSION lo SCHEMA lo_ext");
			exec_sql("CREATE TABLE lo_ext.ext_files (content lo_ext.lo)");
			store_file("lo of the lo extension, outside the search_path",
					   "lo_ext.ext_files", "UseServerSidePrepare=1");
		}
		else
			printf("\nSkipped, the lo extension is not available\n");

		/*
		 * The schema lo_owner is created after the temporary schema of
		 * this session, which holds pg_temp.lo. The connection that
		 * store_file() makes must take lo_owner.lo, not pg_temp.lo.
		 */
		exec_sql("CREATE SCHEMA lo_owner");
		exec_sql("CREATE DOMAIN lo_owner.lo AS oid");
		exec_sql("CREATE TABLE lo_owner.files (content lo_owner.lo)");
		exec_sql("ALTER DATABASE " TEST_DB
				 " SET search_path TO lo_owner, public");
		store_file("lo in the search_path, a domain over oid", "files", "");
	}

	test_disconnect();
	exec_on_default_db("DROP DATABASE " TEST_DB);
	exec_on_default_db("DROP ROLE " TEST_ROLE);
	return 0;
}
