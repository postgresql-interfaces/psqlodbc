/*
 * Test SQLForeignKeys against a server that closes the connection while
 * the driver looks up a key column name.
 *
 * For a server older than 8.1, SQLForeignKeys reads the key columns from
 * the arguments of the foreign key triggers. For a column name with a
 * byte of 0x80 or more, it switches the client encoding to the server
 * encoding to look up the name, and back. The test runs a fake server
 * in a child process that reports version 8.0.0 and returns one such
 * trigger. In the first run the server answers every statement, and the
 * test reports how many SET CLIENT_ENCODING statements it received: one
 * to switch and one to switch back, for each of the two key columns. In
 * the second run the server answers the first SET CLIENT_ENCODING with a
 * FATAL error and closes the connection. SQLForeignKeys must then return.
 * A driver that sends a statement on the closed connection and reads its
 * result without a test for NULL crashes instead.
 *
 * The fake server listens on a loopback TCP port. On Windows the test is
 * skipped, as it uses fork().
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifndef WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#define BOOLOID		16
#define BYTEAOID	17
#define INT2OID		21
#define TEXTOID		25
#define OIDOID		26

/* Seconds after which the fake server gives up and exits. */
#define SERVER_LIMIT	60

typedef struct
{
	char		data[8192];
	size_t		len;
} Message;

static void
put_bytes(Message *m, const void *p, size_t n)
{
	if (m->len + n > sizeof(m->data))
		_exit(100);
	memcpy(m->data + m->len, p, n);
	m->len += n;
}

static void
put_int32(Message *m, unsigned int v)
{
	unsigned char b[4] = {v >> 24, v >> 16, v >> 8, v};

	put_bytes(m, b, 4);
}

static void
put_int16(Message *m, unsigned int v)
{
	unsigned char b[2] = {v >> 8, v};

	put_bytes(m, b, 2);
}

static void
put_string(Message *m, const char *s)
{
	put_bytes(m, s, strlen(s) + 1);
}

/* Append a message of the given type, with the body in b. */
static void
put_message(Message *out, char type, const Message *b)
{
	put_bytes(out, &type, 1);
	put_int32(out, (unsigned int) b->len + 4);
	put_bytes(out, b->data, b->len);
}

static void
put_result(Message *out, int ncols, const int *types,
		   const char *const *values)
{
	Message		b;
	int			i;

	b.len = 0;
	put_int16(&b, ncols);
	for (i = 0; i < ncols; i++)
	{
		put_string(&b, "column");
		put_int32(&b, 0);
		put_int16(&b, 0);
		put_int32(&b, types[i]);
		put_int16(&b, 0xffff);
		put_int32(&b, 0xffffffff);
		put_int16(&b, 0);
	}
	put_message(out, 'T', &b);
	if (values)
	{
		b.len = 0;
		put_int16(&b, ncols);
		for (i = 0; i < ncols; i++)
		{
			put_int32(&b, (unsigned int) strlen(values[i]));
			put_bytes(&b, values[i], strlen(values[i]));
		}
		put_message(out, 'D', &b);
	}
	b.len = 0;
	put_string(&b, values ? "SELECT 1" : "SELECT 0");
	put_message(out, 'C', &b);
}

static void
put_ready(Message *out)
{
	Message		b;

	b.len = 0;
	put_bytes(&b, "I", 1);
	put_message(out, 'Z', &b);
}

static int
read_full(int fd, void *p, size_t n)
{
	size_t		got = 0;

	while (got < n)
	{
		ssize_t		r = read(fd, (char *) p + got, n - got);

		if (r <= 0)
			return -1;
		got += r;
	}
	return 0;
}

static unsigned int
get_int32(const unsigned char *b)
{
	return ((unsigned int) b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3];
}

static void
send_all(int fd, const Message *m)
{
	if (write(fd, m->data, m->len) != (ssize_t) m->len)
		_exit(101);
}

/*
 * Serve one connection. Exit with the number of SET CLIENT_ENCODING
 * statements received.
 */
static void
fake_server(int listener, int drop)
{
	/* the key column name is "größe" in UTF-8 */
	static const char *const trigger[] = {
		"fk\\000referencing\\000referenced\\000UNSPECIFIED\\000"
		"gr\xc3\xb6\xc3\x9f" "e\\000gr\xc3\xb6\xc3\x9f" "e\\000",
		"6", "f", "f", "RI_FKey_noaction_upd", "RI_FKey_noaction_del",
		"1", "2", "referencing", "fk", "public"
	};
	static const int trigger_types[] = {
		BYTEAOID, INT2OID, BOOLOID, BOOLOID, TEXTOID, TEXTOID,
		OIDOID, OIDOID, TEXTOID, TEXTOID, TEXTOID
	};
	static const int text_type[] = {TEXTOID};
	static const int pkey_types[] = {
		TEXTOID, INT2OID, TEXTOID, TEXTOID, TEXTOID
	};
	static const char *const public_value[] = {"public"};
	static const char *const utf8_value[] = {"UTF8"};
	int			fd;
	int			nset = 0;
	unsigned char hdr[5];
	char	   *body;
	unsigned int len;
	Message		out, b;

	alarm(SERVER_LIMIT);
	if ((fd = accept(listener, NULL, NULL)) < 0)
		_exit(102);

	/* startup, after any SSL or GSS encryption request */
	for (;;)
	{
		if (read_full(fd, hdr, 4) < 0)
			_exit(103);
		len = get_int32(hdr);
		if (len < 8 || len > 10000 || NULL == (body = malloc(len)))
			_exit(104);
		if (read_full(fd, body, len - 4) < 0)
			_exit(105);
		if (len == 8 && (get_int32((unsigned char *) body) == 80877103 ||
						 get_int32((unsigned char *) body) == 80877104))
		{
			free(body);
			if (write(fd, "N", 1) != 1)
				_exit(106);
			continue;
		}
		free(body);
		break;
	}
	out.len = 0;
	b.len = 0;
	put_int32(&b, 0);
	put_message(&out, 'R', &b);
	b.len = 0;
	put_string(&b, "server_version");
	put_string(&b, "8.0.0");
	put_message(&out, 'S', &b);
	b.len = 0;
	put_string(&b, "client_encoding");
	put_string(&b, "UTF8");
	put_message(&out, 'S', &b);
	put_ready(&out);
	send_all(fd, &out);

	/* simple queries until Terminate */
	while (read_full(fd, hdr, 5) == 0 && 'Q' == hdr[0])
	{
		len = get_int32(hdr + 1);
		if (len < 5 || len > 1000000 || NULL == (body = malloc(len - 3)))
			_exit(107);
		if (read_full(fd, body, len - 4) < 0)
			_exit(108);
		body[len - 4] = '\0';
		out.len = 0;
		if (strncmp(body, "SET CLIENT_ENCODING", 19) == 0)
		{
			nset++;
			if (drop)
			{
				b.len = 0;
				put_bytes(&b, "S", 1);
				put_string(&b, "FATAL");
				put_bytes(&b, "C", 1);
				put_string(&b, "57P01");
				put_bytes(&b, "M", 1);
				put_string(&b, "terminating connection");
				put_bytes(&b, "", 1);
				put_message(&out, 'E', &b);
				send_all(fd, &out);
				free(body);
				break;
			}
		}
		if (strncmp(body, "SET", 3) == 0)
		{
			b.len = 0;
			put_string(&b, "SET");
			put_message(&out, 'C', &b);
		}
		else if (strstr(body, "pt.tgargs"))
			put_result(&out, 11, trigger_types, trigger);
		else if (strstr(body, "current_schema()"))
			put_result(&out, 1, text_type, public_value);
		else if (strstr(body, "getdatabaseencoding()"))
			put_result(&out, 1, text_type, utf8_value);
		else if (strstr(body, "ta.attname"))
			put_result(&out, 5, pkey_types, NULL);
		else
			put_result(&out, 1, text_type, NULL);
		put_ready(&out);
		send_all(fd, &out);
		free(body);
	}
	shutdown(fd, SHUT_RDWR);
	close(fd);
	_exit(nset);
}

static void
run(int drop)
{
	SQLRETURN	rc;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	struct sockaddr_in addr;
	socklen_t	addrlen = sizeof(addr);
	char		connstr[512];
	int			listener, status, rows = 0;
	pid_t		pid;

	listener = socket(AF_INET, SOCK_STREAM, 0);
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = 0;
	if (listener < 0 ||
		bind(listener, (struct sockaddr *) &addr, sizeof(addr)) < 0 ||
		listen(listener, 1) < 0 ||
		getsockname(listener, (struct sockaddr *) &addr, &addrlen) < 0)
	{
		printf("could not listen\n");
		exit(1);
	}
	fflush(stdout);
	if ((pid = fork()) < 0)
	{
		printf("fork failed\n");
		exit(1);
	}
	if (pid == 0)
		fake_server(listener, drop);
	close(listener);

	snprintf(connstr, sizeof(connstr),
			 "DSN=%s;Servername=127.0.0.1;Port=%u;Database=fake;"
			 "Username=fake;SSLmode=disable;UseDeclareFetch=0;"
			 "UseServerSidePrepare=0", get_test_dsn(),
			 (unsigned) ntohs(addr.sin_port));
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &hdbc);
	CHECK_CONN_RESULT(rc, "failed to allocate connection handle", hdbc);
	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "SQLDriverConnect to the fake server failed",
					  hdbc);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", hdbc);

	rc = SQLForeignKeys(hstmt, NULL, 0, NULL, 0,
						(SQLCHAR *) "referenced", SQL_NTS,
						NULL, 0, NULL, 0, NULL, 0);
	while (SQL_SUCCEEDED(rc) && SQL_SUCCEEDED(SQLFetch(hstmt)))
		rows++;
	printf("%s: SQLForeignKeys returned, %d row%s\n",
		   drop ? "connection closed" : "statements answered",
		   rows, rows == 1 ? "" : "s");

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	SQLDisconnect(hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);

	if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status))
	{
		printf("the fake server did not exit\n");
		exit(1);
	}
	if (!drop)
		printf("SET CLIENT_ENCODING received %d times\n",
			   WEXITSTATUS(status));
}
#endif

int
main(int argc, char **argv)
{
#ifdef WIN32
	printf("Skipped, the test uses fork()\n");
	return 0;
#else
	SQLRETURN	rc;

	/* test_connect() would allocate it, with a connection */
	rc = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env);
	if (!SQL_SUCCEEDED(rc))
	{
		printf("SQLAllocHandle failed\n");
		exit(1);
	}
	SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER) SQL_OV_ODBC3, 0);

	run(0);
	run(1);

	SQLFreeHandle(SQL_HANDLE_ENV, env);
	return 0;
#endif
}
