/*--------
 * Module:			parse.c
 *
 * Description:		This module contains routines related to parsing SQL
 *					statements.  This can be useful for two reasons:
 *
 *					1. So the query does not actually have to be executed
 *					to return data about it
 *
 *					2. To be able to return information about precision,
 *					nullability, aliases, etc. in the functions
 *					SQLDescribeCol and SQLColAttributes.  Currently,
 *					Postgres doesn't return any information about
 *					these things in a query.
 *
 * Classes:			none
 *
 * API functions:	none
 *
 * Comments:		See "readme.txt" for copyright and license information.
 *--------
 */
/* Multibyte support	Eiji Tokuya 2001-03-15 */

#include "psqlodbc.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>

#include "statement.h"
#include "connection.h"
#include "qresult.h"
#include "pgtypes.h"
#include "pgapifunc.h"
#include "catfunc.h"
#include "convert.h"

#include "multibyte.h"
#include "misc.h"

#define FLD_INCR	32
#define TAB_INCR	8
#define COLI_INCR	16
#define COLI_RECYCLE	128

static const char *getNextToken(int ccsc, char escape_in_literal,
								const char *start, const char *s,
								char *token, int smax, char *delim,
								char *quote, char *dquote, char *uescape,
								char *numeric);
static	void	getColInfo(COL_INFO *col_info, FIELD_INFO *fi, int k);
static	char	searchColInfo(COL_INFO *col_info, FIELD_INFO *fi);
static	BOOL	getColumnsInfo(ConnectionClass *, TABLE_INFO *, OID, StatementClass *);

Int4 FI_precision(const FIELD_INFO *fi)
{
	OID	ftype;

	if (!fi)	return -1;
	ftype = FI_type(fi);
	switch (ftype)
	{
		case PG_TYPE_NUMERIC:
			return fi->column_size;
		case PG_TYPE_DATETIME:
		case PG_TYPE_TIMESTAMP_NO_TMZONE:
			return fi->decimal_digits;
	}
	return 0;
}
Int4 FI_scale(const FIELD_INFO *fi)
{
	OID	ftype;

	if (!fi)	return -1;
	ftype = FI_type(fi);
	switch (ftype)
	{
		case PG_TYPE_NUMERIC:
			return fi->decimal_digits;
	}
	return 0;
}

/*
 * Skip white space and SQL comments ("--" to the end of the line and
 * block comments, which nest) the way the backend and convert.c do.
 * Otherwise the text of a comment would be tokenized as SQL, and an
 * unpaired quote in it would turn the following literal inside out.
 */
static const UCHAR *
skip_blanks_and_comments(const UCHAR *tstr)
{
	int	level;

	for (;;)
	{
		if (isspace((UCHAR) *tstr))
			tstr++;
		else if ('-' == tstr[0] && '-' == tstr[1])
		{
			while (*tstr && PG_LINEFEED != *tstr && PG_CARRIAGE_RETURN != *tstr)
				tstr++;
		}
		else if ('/' == tstr[0] && '*' == tstr[1])
		{
			for (level = 1, tstr += 2; *tstr && level > 0;)
			{
				if ('/' == tstr[0] && '*' == tstr[1])
				{
					level++;
					tstr += 2;
				}
				else if ('*' == tstr[0] && '/' == tstr[1])
				{
					level--;
					tstr += 2;
				}
				else
					tstr++;
			}
		}
		else
			return tstr;
	}
}

/*
 * Is str the start of an identifier with Unicode escapes, U&"..."? As in
 * the server's lexer the prefix is in either case and takes no white space.
 * The caller knows that str starts a token.
 */
static BOOL
isUnicodeIdentifierStart(const UCHAR *str)
{
	return ('U' == str[0] || 'u' == str[0]) &&
		'&' == str[1] && IDENTIFIER_QUOTE == str[2];
}

static const char *
getNextToken(
	int ccsc, /* client encoding */
	char escape_ch,
	const char *start, /* beginning of the statement that s points into */
	const char *s, char *token, int smax, char *delim, char *quote,
	char *dquote,
	char *uescape, /* the token is an identifier with Unicode escapes */
	char *numeric)
{
	size_t		out = 0;
	size_t		taglen, contlen;
	char		in_quote, in_dollar_quote, in_escape;
	const	UCHAR	*tag;
	encoded_str	encstr;
	char		escape_in_literal;
	const UCHAR *tstr = (const UCHAR *) s;
	UCHAR	tchar, qc;

	if (smax <= 1)
		return NULL;

	smax--;

	/* skip leading delimiters */
	while (tstr = skip_blanks_and_comments(tstr), *tstr == ',')
	{
		/* MYLOG(0, "skipping '%c'\n", *tstr); */
		tstr++;
	}

	if (*tstr == '\0')
	{
		token[0] = '\0';
		return NULL;
	}

	if (quote)
		*quote = FALSE;
	if (dquote)
		*dquote = FALSE;
	if (uescape)
		*uescape = FALSE;
	if (numeric)
		*numeric = FALSE;

	encoded_str_constr(&encstr, ccsc, (const char *) tstr);
	/* get the next token */
	for (tchar = encoded_nextchar(&encstr); tchar && out < smax; tstr++, tchar = encoded_nextchar(&encstr))
	{
		if (MBCS_NON_ASCII(encstr))
		{
			token[out++] = tchar;
			continue;
		}
		if (isspace(tchar) || tchar == ',')
			break;
		/* Handle quoted stuff */
		in_quote = in_dollar_quote = FALSE;
		taglen = 0;
		tag = NULL;
		escape_in_literal = '\0';
		if (out == 0)
		{
			qc = tchar;
			if (qc == DOLLAR_QUOTE)
			{
				/*
				 * As in the server, only a well-formed tag opens a
				 * dollar quote. Any other '$', like the one of $1,
				 * is a token of its own.
				 */
				taglen = findTag((const char *) tstr, ccsc);
				if (taglen > 0)
				{
					in_quote = in_dollar_quote = TRUE;
					tag = tstr;
					tstr += (taglen - 1);
					encoded_position_shift(&encstr, taglen - 1);
					if (quote)
						*quote = TRUE;
				}
			}
			else if (qc == LITERAL_QUOTE)
			{
				in_quote = TRUE;
				if (quote)
					*quote = TRUE;
				escape_in_literal = escape_ch;
				if (!escape_in_literal)
				{
					if (isEscapeStringStart(start, tstr - (const UCHAR *) start))
						escape_in_literal = ESCAPE_IN_LITERAL;
				}
			}
			else if (qc == IDENTIFIER_QUOTE)
			{
				in_quote = TRUE;
				if (dquote)
					*dquote = TRUE;
			}
			else if (isUnicodeIdentifierStart(tstr))
			{
				/*
				 * U&"..." is one identifier for the server, not a name
				 * U, an operator and a quoted name. It is scanned as a
				 * quoted identifier. The escapes are not decoded, so the
				 * token is not the name, and the caller is told so.
				 */
				tstr += 2;
				encoded_position_shift(&encstr, 2);
				qc = IDENTIFIER_QUOTE;
				in_quote = TRUE;
				if (dquote)
					*dquote = TRUE;
				if (uescape)
					*uescape = TRUE;
			}
		} /* out == 0 */
		if (in_quote) /* dquote, dollar_quote */
		{
			in_escape = FALSE;
			/*
			 * Scan up to the closing quote even after the token buffer
			 * is full (the token is then truncated), so that the rest
			 * of the literal is never taken for SQL text.
			 */
			for (tstr++, tchar = encoded_nextchar(&encstr); tchar != '\0'; tstr++, tchar = encoded_nextchar(&encstr))
			{
				if (MBCS_NON_ASCII(encstr))
				{
					/* an escape takes a multibyte character too */
					in_escape = FALSE;
					if (out < smax)
						token[out++] = tchar;
					continue;
				}
				if (in_escape)
					in_escape = FALSE;
				else if (tchar == qc)
				{
					if (!in_dollar_quote)
					{
						/*
						 * Peek at the next byte to see if this is a '' or
						 * "", i.e a quote character that has been escaped
						 * by doubling it.
						 */
						if (tstr[1] == qc)
						{
							tstr++;
							tchar = encoded_nextchar(&encstr);
						}
						else if (LITERAL_QUOTE == qc &&
							 (contlen = literalContinues(
								(const char *) tstr, encstr.ccsc)) > 0)
						{
							/* the literal goes on at a quote after a newline */
							tstr += contlen;
							encoded_position_shift(&encstr, contlen);
							continue;
						}
						else
							break;
					}
					else if (strncmp((const char *) tstr, (const char *) tag, taglen) == 0)
					{
						/*
						 * Step to the last '$' of the closing tag. tchar
						 * stays that '$', so that the tchar == qc test
						 * after the loop steps over it. A '$' left in
						 * place opens another dollar quote.
						 */
						tstr += (taglen - 1);
						encoded_position_shift(&encstr, taglen - 1);
						break;
					}
					if (out < smax)
						token[out++] = tchar;
				}
				else if (LITERAL_QUOTE == qc && tchar == escape_in_literal)
				{
					in_escape = TRUE;
				}
				else if (out < smax)
				{
					token[out++] = tchar;
				}
			} /* for */
			if (tchar == qc)
				tstr++;
			break;
		} /* in_quote */

		/* Check for numeric literals */
		if (out == 0 && isdigit(tchar))
		{
			if (numeric)
				*numeric = TRUE;
			token[out++] = tchar;
			tstr++;
			while ((isalnum(*tstr) || *tstr == '.') && out < smax)
			{
				token[out++] = *tstr;
				tstr++;
			}

			break;
		}

		/*
		 * '$' may appear inside an identifier (though not at its start),
		 * so it continues a word that has already begun.
		 */
		if (ispunct(tchar) && tchar != '_' &&
		    !(tchar == DOLLAR_QUOTE && out > 0))
		{
			MYLOG(0, "got ispunct: s[] = '%c'\n", tchar);

			if (out == 0)
			{
				token[out++] = tchar;
				tstr++;
			}
			break;
		}

		if (out < smax)
			token[out++] = tchar;
	} /* for */

	/* MYLOG(0, "done -- s[] = '%c'\n", *tstr); */

	token[out] = '\0';

	/* find the delimiter  */
	tstr = skip_blanks_and_comments(tstr);

	/* return the most priority delimiter */
	if (*tstr == ',')
	{
		if (delim)
			*delim = *tstr;
	}
	else if (*tstr == '\0')
	{
		if (delim)
			*delim = '\0';
	}
	else
	{
		if (delim)
			*delim = ' ';
	}

	/* skip trailing blanks  */
	tstr = skip_blanks_and_comments(tstr);

	return (const char *) tstr;
}

static void
getColInfo(COL_INFO *col_info, FIELD_INFO *fi, int k)
{
	char	   *str;

MYLOG(DETAIL_LOG_LEVEL, "entering non-manual result\n");
	fi->dquote = TRUE;
	STR_TO_NAME(fi->column_name, QR_get_value_backend_text(col_info->result, k, COLUMNS_COLUMN_NAME));

	fi->columntype = (OID) QR_get_value_backend_int(col_info->result, k, COLUMNS_FIELD_TYPE, NULL);
	fi->typmod = QR_get_value_backend_int(col_info->result, k,
										  COLUMNS_ATTTYPMOD, NULL);
	fi->column_size = QR_get_value_backend_int(col_info->result, k, COLUMNS_PRECISION, NULL);
	fi->length = QR_get_value_backend_int(col_info->result, k, COLUMNS_LENGTH, NULL);
	if (str = QR_get_value_backend_text(col_info->result, k, COLUMNS_SCALE), str)
		fi->decimal_digits = pg_atoi(str);
	else
		fi->decimal_digits = -1;
	fi->nullable = QR_get_value_backend_int(col_info->result, k, COLUMNS_NULLABLE, NULL);
	fi->display_size = QR_get_value_backend_int(col_info->result, k, COLUMNS_DISPLAY_SIZE, NULL);
	fi->auto_increment = QR_get_value_backend_int(col_info->result, k, COLUMNS_AUTO_INCREMENT, NULL);
}


static char
searchColInfo(COL_INFO *col_info, FIELD_INFO *fi)
{
	int			k,
				cmp, attnum, atttypmod;
	OID			basetype;
	const char	   *col;

MYLOG(DETAIL_LOG_LEVEL, "entering num_cols=" FORMAT_ULEN " col=%s\n", QR_get_num_cached_tuples(col_info->result), PRINT_NAME(fi->column_name));
	if (fi->attnum < 0)
		return FALSE;
	for (k = 0; k < QR_get_num_cached_tuples(col_info->result); k++)
	{
		if (fi->attnum > 0)
		{
			attnum = QR_get_value_backend_int(col_info->result, k, COLUMNS_PHYSICAL_NUMBER, NULL);
			if (basetype = (OID) strtoul(QR_get_value_backend_text(col_info->result, k, COLUMNS_BASE_TYPEID), NULL, 10), 0 == basetype)
				basetype = (OID) strtoul(QR_get_value_backend_text(col_info->result, k, COLUMNS_FIELD_TYPE), NULL, 10);
			atttypmod = QR_get_value_backend_int(col_info->result, k, COLUMNS_ATTTYPMOD, NULL);
MYLOG(DETAIL_LOG_LEVEL, "%d attnum=%d\n", k, attnum);
			if (attnum == fi->attnum &&
			    basetype == fi->basetype &&
			    atttypmod == fi->typmod)
			{
				getColInfo(col_info, fi, k);
				MYLOG(0, "PARSE: searchColInfo by attnum=%d\n", attnum);
				return TRUE;
			}
		}
		else if (NAME_IS_VALID(fi->column_name))
		{
			col = QR_get_value_backend_text(col_info->result, k, COLUMNS_COLUMN_NAME);
MYLOG(DETAIL_LOG_LEVEL, "%d col=%s\n", k, col);
			/*
			 * The parser already folded an unquoted name to lower
			 * case, as the server does, so always compare exactly.
			 */
			cmp = strcmp(col, GET_NAME(fi->column_name));
			if (!cmp)
			{
				if (!fi->dquote)
					STR_TO_NAME(fi->column_name, col);
				getColInfo(col_info, fi, k);

				MYLOG(0, "PARSE: \n");
				return TRUE;
			}
		}
	}

	return FALSE;
}

/*
 *	lower the unquoted name
 *
 * Return FALSE when the server folds the unquoted name in a way the driver
 * can't (see CC_cannot_fold_identifier()). The name is then not the one
 * the server uses, and the statement must not be resolved with it.
 */
static
BOOL lower_the_name(char *name, ConnectionClass *conn, int ccsc, BOOL dquote)
{
	if (!dquote)
	{
		char		*ptr;
		encoded_str	encstr;

		if (CC_cannot_fold_identifier(conn, name, strlen(name)))
			return FALSE;
		encoded_str_constr(&encstr, ccsc, name);

		/* lower case table name */
		for (ptr = name; *ptr; ptr++)
		{
			encoded_nextchar(&encstr);
			if (!MBCS_NON_ASCII(encstr))
				*ptr = IDENT_TOLOWER(*ptr);
		}
	}
	return TRUE;
}

/*
 * Copy src to dst, writing each occurrence of dup twice. Return FALSE and
 * leave dst empty when the result and its terminator do not fit in dstsize
 * bytes.
 */
static BOOL
copy_doubling(char *dst, size_t dstsize, const char *src, char dup)
{
	size_t	si, di = 0;

	for (si = 0; src[si] != '\0'; si++)
	{
		size_t	need = (src[si] == dup) ? 2 : 1;

		if (di + need >= dstsize)
		{
			dst[0] = '\0';
			return FALSE;
		}
		if (src[si] == dup)
			dst[di++] = dup;
		dst[di++] = src[si];
	}
	dst[di] = '\0';
	return TRUE;
}

/*
 *	Check relhasoids(before PG12), relhssubclass and get some relevant information.
 */
BOOL CheckPgClassInfo(StatementClass *stmt)
{
	const COL_INFO *coli;
	int	table_info;
	TABLE_INFO	*ti;
	BOOL	hasoids = FALSE, hassubclass =FALSE, keyFound = FALSE;

MYLOG(0, "Entering\n");
	if (0 != SC_checked_hasoids(stmt))
		return TRUE;
	if (!stmt->ti || !stmt->ti[0])
		return FALSE;
	ti = stmt->ti[0];
	MYLOG(DETAIL_LOG_LEVEL, "ti->col_info=%p\n", ti->col_info);
	if (TI_checked_hasoids(ti))
		;
	else if (coli = ti->col_info, NULL != coli)
	{
		table_info = coli->table_info;
		if (0 == (table_info & TBINFO_HASSUBCLASS))
		{
			TI_set_has_no_subclass(ti);
		}
		else
		{
			hassubclass = TRUE;
			TI_set_hassubclass(ti);
			STR_TO_NAME(ti->bestitem, TABLEOID_NAME);
			STRX_TO_NAME(ti->bestqual, "\"" TABLEOID_NAME "\" operator(pg_catalog.=) %u");
		}
		if (!hassubclass)
		{
			if (0 == (table_info & TBINFO_HASOIDS))
			{
				TI_set_has_no_oids(ti);
			}
			else
			{
				hasoids = TRUE;
				TI_set_hasoids(ti);
				STR_TO_NAME(ti->bestitem, OID_NAME);
				STRX_TO_NAME(ti->bestqual, "\"" OID_NAME "\" operator(pg_catalog.=) %u");
			}
		}
		ti->table_oid = coli->table_oid;
		if (!hasoids && !hassubclass)
		{
			QResultClass	*res = coli->result;
			int	num_tuples = res ? QR_get_num_cached_tuples(res) : -1;

			if (num_tuples > 0)
			{
				int	i;

				for (i = 0; i < num_tuples; i++)
				{
					if (QR_get_value_backend_int(res, i, COLUMNS_AUTO_INCREMENT, NULL) != 0&&
					    QR_get_value_backend_int(res, i, COLUMNS_FIELD_TYPE, NULL) == PG_TYPE_INT4)
					{
						char		query[512];
						char		quoted[256];
						char		pctsafe[2 * 256];
						const char	*colname;

						/*
						 * The column name comes from the server. The
						 * driver places bestitem between double quotes in
						 * its keyset and positioned-update queries, so
						 * bestitem holds the name with each '"' doubled.
						 * bestqual is used as a printf-style format string
						 * (appendPQExpBuffer(&buf, bestqual, oid)), so its
						 * copy of the name also has each '%' doubled. A
						 * name too long for these buffers is not used as
						 * the row identifier.
						 */
						colname = QR_get_value_backend_text(res, i,
											COLUMNS_COLUMN_NAME);
						if (NULL == colname ||
							!copy_doubling(quoted, sizeof(quoted),
										   colname, IDENTIFIER_QUOTE) ||
							!copy_doubling(pctsafe, sizeof(pctsafe),
										   quoted, '%') ||
							strlen(pctsafe) + sizeof("\"\" = %d") >
								sizeof(query))
							continue;
						STR_TO_NAME(ti->bestitem, quoted);
						SPRINTF_FIXED(query, "\"%s\" = %%d", pctsafe);
						STRX_TO_NAME(ti->bestqual, query);
						break;
					}
				}
			}
		}
		TI_set_hasoids_checked(ti);
	}
	else
		return FALSE;

	stmt->num_key_fields = PG_NUM_NORMAL_KEYS;
	if (TI_has_subclass(ti))
		keyFound = FALSE;
	else if (TI_has_oids(ti))
		keyFound = TRUE;
	else if (NAME_IS_NULL(ti->bestqual))
	{
		keyFound = TRUE;
		stmt->num_key_fields--;
	}
	else
		keyFound = TRUE;
	MYLOG(DETAIL_LOG_LEVEL, "subclass=%d oids=%d bestqual=%s keyFound=%d num_key_fields=%d\n", TI_has_subclass(ti), TI_has_oids(ti), PRINT_NAME(ti->bestqual), keyFound, stmt->num_key_fields);

	SC_set_checked_hasoids(stmt, keyFound);

	return TRUE;
}

static BOOL increaseNtab(StatementClass *stmt, const char *func)
{
	TABLE_INFO	**ti = stmt->ti, *wti;

	if (!(stmt->ntab % TAB_INCR))
	{
		SC_REALLOC_return_with_error(ti, TABLE_INFO *, (stmt->ntab + TAB_INCR) * sizeof(TABLE_INFO *), stmt, "PGAPI_AllocStmt failed in parse_statement for TABLE_INFO", FALSE);
		stmt->ti = ti;
	}
	wti = ti[stmt->ntab] = (TABLE_INFO *) malloc(sizeof(TABLE_INFO));
	if (wti == NULL)
	{
		SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "PGAPI_AllocStmt failed in parse_statement for TABLE_INFO(2).", func);
		return FALSE;
	}

	TI_Constructor(wti, SC_get_conn(stmt));
	stmt->ntab++;
	return TRUE;
}

static void setNumFields(IRDFields *irdflds, size_t numFields)
{
	FIELD_INFO	**fi = irdflds->fi;
	size_t		nfields = irdflds->nfields;

	if (numFields < nfields)
	{
		int	i;

		for (i = (int) numFields; i < (int) nfields; i++)
		{
			if (fi[i])
				fi[i]->flag = 0;
		}
	}
	irdflds->nfields = (UInt4) numFields;
}

void SC_initialize_cols_info(StatementClass *stmt, BOOL DCdestroy, BOOL parseReset)
{
	IRDFields	*irdflds = SC_get_IRDF(stmt);

	/* Free the parsed table information */
	if (stmt->ti)
	{
		FIELD_INFO	**fi = irdflds->fi;
		int		i;

		/*
		 * The field information (including already retired ones which
		 * may be revived later by SC_describe_ok()) must not keep
		 * pointing at the TABLE_INFOs freed here.
		 */
		ConnectionClass	*conn = SC_get_conn(stmt);
		int		entered = 0;

		for (i = 0; fi && i < (int) irdflds->allocated; i++)
		{
			if (fi[i])
				fi[i]->ti = NULL;
		}
		/* the refcnt of the connection's column info, see getCOLIfromTI() */
		if (conn)
			ENTER_INNER_CONN_CS(conn, entered);
		TI_Destructor(stmt->ti, stmt->ntab);
		if (conn)
			CLEANUP_FUNC_CONN_CS(entered, conn);
		free(stmt->ti);
		stmt->ti = NULL;
	}
	stmt->ntab = 0;
	if (DCdestroy) /* Free the parsed field information */
		DC_Destructor((DescriptorClass *) SC_get_IRD(stmt));
	else
		setNumFields(irdflds, 0);
	if (parseReset)
	{
		stmt->parse_status = STMT_PARSE_NONE;
		SC_reset_updatable(stmt);
	}
}

static BOOL allocateFields(IRDFields *irdflds, size_t sizeRequested)
{
	FIELD_INFO	**fi = irdflds->fi;
	size_t		alloc_size, incr_size;

	if (sizeRequested <= irdflds->allocated)
		return TRUE;
	alloc_size = (0 != irdflds->allocated ? irdflds->allocated : FLD_INCR);
	for (; alloc_size < sizeRequested; alloc_size *= 2)
			;
	incr_size = sizeof(FIELD_INFO *) * (alloc_size - irdflds->allocated);

	fi = (FIELD_INFO **) realloc(fi, alloc_size * sizeof(FIELD_INFO *));
	if (!fi)
	{
		irdflds->fi = NULL;
		irdflds->allocated = irdflds->nfields = 0;
		return FALSE;
	}
	pg_memset(&fi[irdflds->allocated], 0, incr_size);
	irdflds->fi = fi;
	irdflds->allocated = (UInt4) alloc_size;

	return TRUE;
}

/*
 *	This function may not be called but when it is called ...
 */
static void xxxxx(StatementClass *stmt, FIELD_INFO *fi, QResultClass *res, int i)
{
	STR_TO_NAME(fi->column_alias, QR_get_fieldname(res, i));
	fi->basetype = QR_get_field_type(res, i);
	if (0 == fi->columntype)
		fi->columntype = fi->basetype;
	if (fi->attnum < 0)
	{
		fi->nullable = FALSE;
		fi->updatable = FALSE;
	}
	else if (fi->attnum > 0)
	{
		int	unknowns_as = 0;
		int	type = pg_true_type(SC_get_conn(stmt), fi->columntype, fi->basetype);

		fi->nullable = TRUE;	/* probably ? */
		fi->column_size = pgtype_column_size(stmt, type, i, unknowns_as);
		fi->length = pgtype_buffer_length(stmt, type, i, unknowns_as);
		fi->decimal_digits = pgtype_decimal_digits(stmt, type, i);
		fi->display_size = pgtype_display_size(stmt, type, i, unknowns_as);
	}

	if (NAME_IS_NULL(fi->column_name))
	{
		switch (fi->attnum)
		{
			case CTID_ATTNUM:
				STR_TO_NAME(fi->column_name, "ctid");
				break;
			case OID_ATTNUM:
				STR_TO_NAME(fi->column_name, OID_NAME);
				break;
			case XMIN_ATTNUM:
				STR_TO_NAME(fi->column_name, XMIN_NAME);
				break;
		}
	}
}

/*
 *	SQLColAttribute tries to set the FIELD_INFO (using protocol 3).
 */
static BOOL
ColAttSet(StatementClass *stmt, TABLE_INFO *rti)
{
	CSTR		func = "ColAttSet";
	QResultClass	*res = SC_get_ExecdOrParsed(stmt);
	IRDFields	*irdflds = SC_get_IRDF(stmt);
	COL_INFO	*col_info = NULL;
	FIELD_INFO	**fi, *wfi;
	OID		reloid = 0;
	Int2		attid;
	int		i, num_fields;
	BOOL		fi_reuse, updatable, call_xxxxx;
	BOOL		refreshed = FALSE;

MYLOG(0, "entering\n");

	if (reloid = rti->table_oid, 0 == reloid)
		return FALSE;
	if (0 != (rti->flags & TI_COLATTRIBUTE))
		return TRUE;
	col_info = rti->col_info;
	if (!QR_command_maybe_successful(res))
		return FALSE;
	if (num_fields = QR_NumPublicResultCols(res), num_fields <= 0)
		return FALSE;
	fi = irdflds->fi;
	if (num_fields > (int) irdflds->allocated)
	{
		if (!allocateFields(irdflds, num_fields))
			return FALSE;
		fi = irdflds->fi;
	}
	setNumFields(irdflds, num_fields);
	updatable = TI_is_updatable(rti);
MYLOG(0, "updatable=%d tab=%d fields=%d", updatable, stmt->ntab, num_fields);
	if (updatable)
	{
		if (1 > stmt->ntab)
			updatable = FALSE;
	}
MYPRINTF(0, "->%d\n", updatable);
	for (i = 0; i < num_fields; i++)
	{
		if (reloid == (OID) QR_get_relid(res, i))
		{
			if (wfi = fi[i], NULL == wfi)
			{
				wfi = (FIELD_INFO *) malloc(sizeof(FIELD_INFO));
				if (wfi == NULL)
				{
					SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "Couldn't allocate memory for field info.", func);
					return FALSE;
				}
				fi_reuse = FALSE;
				fi[i] = wfi;
			}
			else if (FI_is_applicable(wfi))
				continue;
			else
				fi_reuse = TRUE;
			FI_Constructor(wfi, fi_reuse);
			attid = (Int2) QR_get_attid(res, i);
			wfi->attnum = attid;
			wfi->basetype = QR_get_field_type(res, i);
			wfi->typmod = QR_get_atttypmod(res, i);
			call_xxxxx = TRUE;
			if (searchColInfo(col_info, wfi))
			{
				STR_TO_NAME(wfi->column_alias, QR_get_fieldname(res, i));
				wfi->basetype = QR_get_field_type(res, i);
				wfi->updatable = updatable;
				call_xxxxx = FALSE;
			}
			else
			{
				/*
				 * The cached info may be stale, so read it again.
				 * Do that only once: it reads the info of all the
				 * columns of the table, so a column which doesn't
				 * match the refreshed info wouldn't match after
				 * another refresh either.
				 */
				if (attid > 0 && !refreshed)
				{
					refreshed = TRUE;
					/*
					 * getColumnsInfo() may replace rti->col_info
					 * (and free the old object), so search the
					 * current one, not the pointer saved above.
					 */
					if (getColumnsInfo(NULL, rti, reloid, stmt) &&
					    searchColInfo(col_info = rti->col_info, wfi))
					{
						STR_TO_NAME(wfi->column_alias, QR_get_fieldname(res, i));
						wfi->basetype = QR_get_field_type(res, i);
						wfi->updatable = updatable;
						call_xxxxx= FALSE;
					}
				}
			}
			if (call_xxxxx)
				xxxxx(stmt, wfi, res, i);
			wfi->ti = rti;
			wfi->flag |= FIELD_COL_ATTRIBUTE;
		}
	}
	if (stmt->updatable < 0)
	{
		if (stmt->ntab > 1)
			updatable = FALSE;
		SC_set_updatable(stmt, updatable);
	}

	rti->flags |= TI_COLATTRIBUTE;
	return TRUE;
}

/*
 *	The OID of the relation that a schema-qualified name refers to in the
 *	catalog, or 0 when there is none, and in *hassubclass whether the
 *	relation has or had children (TRUE when unknown). The names are matched as
 *	PGAPI_Columns() matches them when getColumnsInfo() looks a table up by
 *	name, and unlike a cast to regclass the query raises no error for a
 *	name that is not a relation.
 */
static OID
getOidFromTable(ConnectionClass *conn, StatementClass *stmt,
				pgNAME schema_name, pgNAME table_name, BOOL *hassubclass)
{
	QResultClass	*res;
	char		query[256 + 2 * ESCAPED_NAME_BUFSIZE];
	char		nspcnv[ESCAPED_NAME_BUFSIZE], relcnv[ESCAPED_NAME_BUFSIZE];
	const char	*oidstr, *subclass;
	OID		reloid = 0;

	*hassubclass = TRUE;
	/* a name that doesn't fit, or an empty one, names no relation */
	if (!identifierEscape_fits(SAFE_NAME(schema_name), sizeof(nspcnv)) ||
	    !identifierEscape_fits(SAFE_NAME(table_name), sizeof(relcnv)))
		return 0;
	if (NULL == identifierEscape((const SQLCHAR *) SAFE_NAME(schema_name),
						SQL_NTS, conn, nspcnv, sizeof(nspcnv), FALSE) ||
	    NULL == identifierEscape((const SQLCHAR *) SAFE_NAME(table_name),
						SQL_NTS, conn, relcnv, sizeof(relcnv), FALSE))
		return 0;
	SPRINTF_FIXED(query,
			 "select c.oid, c.relhassubclass from pg_catalog.pg_class c"
			 " inner join pg_catalog.pg_namespace n"
			 " on n.oid operator(pg_catalog.=) c.relnamespace"
			 " where c.relname operator(pg_catalog.=) %s'%s'"
			 " and n.nspname operator(pg_catalog.=) %s'%s'",
			 CC_literal_prefix(conn), relcnv, CC_literal_prefix(conn), nspcnv);
	res = CC_send_query(conn, query, NULL,
						READ_ONLY_QUERY | ROLLBACK_ON_ERROR, stmt);
	if (QR_command_maybe_successful(res) &&
	    QR_get_num_total_tuples(res) == 1 &&
	    QR_NumResultCols(res) >= 2 &&
	    NULL != (oidstr = QR_get_value_backend_text(res, 0, 0)))
	{
		reloid = (OID) strtoul(oidstr, NULL, 10);
		subclass = QR_get_value_backend_text(res, 0, 1);
		*hassubclass = (NULL == subclass || 'f' != subclass[0]);
	}
	QR_Destructor(res);
	return reloid;
}

static BOOL
getCOLIfromTable(ConnectionClass *conn, StatementClass *stmt, pgNAME *schema_name, pgNAME table_name, COL_INFO **coli)
{
	int	colidx;
	OID	reloid = 0;
	BOOL	found = FALSE, probed = FALSE, hassubclass = TRUE;

	*coli = NULL;
	if (NAME_IS_NULL(table_name))
		return TRUE;
	if (NAME_IS_NULL(*schema_name))
	{
		QResultClass	*res;
		char		token[256 + ESCAPED_NAME_BUFSIZE];
		char		relcnv[ESCAPED_NAME_BUFSIZE];
		const char	*escaped;
		BOOL		tblFound = FALSE;

		/*
		 * Let the server resolve the unqualified name. The cached
		 * current_schema() is no substitute for that: it goes stale
		 * whenever search_path changes in a way the driver doesn't
		 * notice (set_config(), a prepared SET, RESET, DISCARD,
		 * ROLLBACK, ...) and it never accounts for pg_temp, so a
		 * schema taken from it could send the positioned UPDATE/
		 * DELETE/INSERT to a same-named table in another schema.
		 */
		if (!identifierEscape_fits(SAFE_NAME(table_name), sizeof(relcnv)))
			return FALSE;
		/* NULL for an empty name, which names no relation */
		escaped = identifierEscape((const SQLCHAR *) SAFE_NAME(table_name), SQL_NTS, conn, relcnv, sizeof(relcnv), TRUE);
		if (NULL == escaped)
			return FALSE;
		/*
		 * pg_catalog has no =(oid, regclass), so a bare = would prefer
		 * such an operator in another schema of the search_path.
		 */
		SPRINTF_FIXED(token,
				 "select n.nspname, c.oid, c.relhassubclass"
				 " from pg_catalog.pg_namespace n, pg_catalog.pg_class c"
				 " where c.relnamespace operator(pg_catalog.=) n.oid"
				 " and c.oid operator(pg_catalog.=)"
				 " %s'%s'::pg_catalog.regclass",
				 CC_literal_prefix(conn), escaped);
		/*
		 * The statement and ROLLBACK_ON_ERROR give this probe a savepoint
		 * of its own. Without them a name that is not a relation the role
		 * can see, a misspelling included, makes the server's error abort
		 * the transaction the application has open, and every statement
		 * after it fails with 25P02. With rollback on error off
		 * (Protocol=7.4-0) there is no savepoint, and the error aborts
		 * the transaction.
		 */
		res = CC_send_query(conn, token, NULL,
							READ_ONLY_QUERY | ROLLBACK_ON_ERROR, stmt);
		if (QR_command_maybe_successful(res))
		{
			/*
			 * The row count alone does not guarantee a column:
			 * a reply with rows but no columns has no tuple
			 * storage, so check the column count before reading.
			 */
			if (QR_get_num_total_tuples(res) == 1 &&
			    QR_NumResultCols(res) >= 3)
			{
				const char	*oidstr = QR_get_value_backend_text(res, 0, 1);
				const char	*subclass = QR_get_value_backend_text(res, 0, 2);

				tblFound = TRUE;
				STR_TO_NAME(*schema_name, QR_get_value_backend_text(res, 0, 0));
				if (NULL != oidstr)
					reloid = (OID) strtoul(oidstr, NULL, 10);
				hassubclass = (NULL == subclass || 'f' != subclass[0]);
				probed = TRUE;
			}
		}
		QR_Destructor(res);
		if (!tblFound)
			return FALSE;
	}
	if (NAME_IS_VALID(*schema_name))
	{
		for (colidx = 0; colidx < conn->ntables; colidx++)
		{
			if (!conn->col_info[colidx]->stale &&
			    !NAMECMP(conn->col_info[colidx]->table_name, table_name) &&
			    !NAMECMP(conn->col_info[colidx]->schema_name, *schema_name))
			{
				COL_INFO	*ccoli = conn->col_info[colidx];

				/*
				 * The names alone don't identify a cached table. The
				 * cache is cleared only by a DROP TABLE or ALTER TABLE
				 * of this connection, so a table that another session
				 * dropped or renamed stays here under a name that a
				 * different table can take. Its column defaults and
				 * key would then go into the SQL the driver makes for
				 * the new table (SELECT @@IDENTITY runs the default
				 * of the identity column). So take an entry only
				 * when it is the table that the name refers to in the
				 * catalog.
				 *
				 * A CREATE TABLE of a partition or of an inheritance
				 * child leaves the OID of the parent as it is. An
				 * entry that says the table has no children then
				 * makes positioned writes find a row by ctid alone,
				 * which matches rows of the children too.
				 */
				if (!probed)
				{
					reloid = getOidFromTable(conn, stmt, *schema_name,
											 table_name, &hassubclass);
					probed = TRUE;
				}
				if (0 == reloid)
					break;
				if (ccoli->table_oid != reloid ||
				    (hassubclass &&
				     0 == (ccoli->table_info & TBINFO_HASSUBCLASS)))
				{
					/* see the stale member of struct col_info */
					ccoli->stale = TRUE;
					continue;
				}
				MYLOG(0, "FOUND col_info table='%s' schema='%s'\n", PRINT_NAME(table_name), PRINT_NAME(*schema_name));
				found = TRUE;
				break;
			}
		}
	}
	*coli = found ? conn->col_info[colidx] : NULL;
	return TRUE; /* success */
}

static BOOL
getColumnsInfo(ConnectionClass *conn, TABLE_INFO *wti, OID greloid, StatementClass *stmt)
{
	BOOL		found = FALSE;
	RETCODE		result;
	HSTMT		hcol_stmt = NULL;
	StatementClass	*col_stmt;
	QResultClass	*res;

	MYLOG(0, "entering Getting PG_Columns for table %u(%s)\n", greloid, PRINT_NAME(wti->table_name));

	if (NULL == conn)
		conn = SC_get_conn(stmt);
	result = PGAPI_AllocStmt(conn, &hcol_stmt, 0);
	if (!SQL_SUCCEEDED(result))
	{
		if (stmt)
			SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "PGAPI_AllocStmt failed in parse_statement for columns.", __FUNCTION__);
		goto cleanup;
	}
	SC_set_rb_owner((StatementClass *) hcol_stmt, stmt);

	col_stmt = (StatementClass *) hcol_stmt;
	/* the application's SQL_ATTR_QUERY_TIMEOUT applies to the query too */
	if (stmt)
		col_stmt->options.stmt_timeout = stmt->options.stmt_timeout;

	if (greloid)
		result = PGAPI_Columns(hcol_stmt, NULL, 0,
				NULL, 0, NULL, 0, NULL, 0,
				PODBC_SEARCH_BY_IDS, greloid, 0);
	else
		result = PGAPI_Columns(hcol_stmt, NULL, 0,
							   (SQLCHAR *) SAFE_NAME(wti->schema_name), SQL_NTS,
							   (SQLCHAR *) SAFE_NAME(wti->table_name), SQL_NTS,
							   NULL, 0,
							   PODBC_NOT_SEARCH_PATTERN, 0, 0);

	MYLOG(0, "        Past PG_Columns\n");
	res = SC_get_ExecdOrParsed(col_stmt);
	if (SQL_SUCCEEDED(result)
		&& res != NULL && QR_get_num_cached_tuples(res) > 0)
	{
		BOOL		coli_exist = FALSE;
		COL_INFO	*coli = NULL, *ccoli = NULL, *tcoli;
		int		 k;
		time_t		acctime = 0;

		MYLOG(0, "      Success\n");
		if (greloid != 0)
		{
			/* We have reloid. Try to find appropriate coli object from connection COL_INFO cache. */
			for (k = 0; k < conn->ntables; k++)
			{
				tcoli = conn->col_info[k];
				if (!tcoli->stale && tcoli->table_oid == greloid)
				{
					if (1 < tcoli->refcnt)
					{
						/*
						 * Statements on other threads refer to this
						 * COL_INFO (refcnt > 1) and read its contents
						 * without the connection lock. Refreshing it in
						 * place would free contents that they read. Take it
						 * out of the cache, as CC_clear_col_info() does:
						 * the last reference frees it. The new column info
						 * goes in another COL_INFO.
						 */
						MYLOG(0, "!!!refcnt %p:%d -> %d\n", tcoli,
							  tcoli->refcnt, tcoli->refcnt - 1);
						tcoli->refcnt--;
						tcoli->acc_time = 0;
						conn->col_info[k] =
							conn->col_info[--conn->ntables];
					}
					else
					{
						/* We found appropriate coli object, use it. */
						coli = tcoli;
						coli_exist = TRUE;
					}
					break;
				}
			}
		}
		if (!coli_exist)
		{
			/* Not found, try to find unused coli or oldest (if overflow) in connection COL_INFO cache. */
			for (k = 0; k < conn->ntables; k++)
			{
				tcoli = conn->col_info[k];
				if (1 < tcoli->refcnt)
					continue; /* This coli object is used somewhere else, skipping it. */
				if (tcoli->stale ||
				    (0 == tcoli->table_oid &&
				    NAME_IS_NULL(tcoli->table_name)) ||
				    strnicmp(SAFE_NAME(tcoli->schema_name), "pg_temp_", 8) == 0)
				{
					/* Found unused coli object, taking it. */
					coli = tcoli;
					coli_exist = TRUE;
					break;
				}
				if (NULL == ccoli || tcoli->acc_time < acctime)
				{
					/* Not yet found. Alongside, searching least recently used coli object. */
					ccoli = tcoli;
					acctime = tcoli->acc_time;
				}
			}
			if (!coli_exist && NULL != ccoli && conn->ntables >= COLI_RECYCLE)
			{
				/* Not found unsed object. Amount of them is on limit. Taking least recently used coli object. */
				coli_exist = TRUE;
				coli = ccoli;
			}
		}
		if (coli_exist)
		{
			/*
			 * We have ready to use coli object, which only the
			 * connection COL_INFO cache table refers to. Cleaning it.
			 */
			free_col_info_contents(coli);
		}
		else
		{
			/* We have no coli object. Must create a new one. */
			if (conn->ntables >= conn->coli_allocated)
			{
				/* No place in connection COL_INFO cache table. Allocating or reallocating. */
				Int4	new_alloc;
				COL_INFO **col_info;

				new_alloc = conn->coli_allocated * 2;
				if (new_alloc <= conn->ntables)
					new_alloc = COLI_INCR;
				MYLOG(0, "PARSE: Allocating col_info at ntables=%d\n", conn->ntables);

				col_info = (COL_INFO **) realloc(conn->col_info, new_alloc * sizeof(COL_INFO *));
				if (!col_info)
				{
					if (stmt)
						SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "PGAPI_AllocStmt failed in parse_statement for col_info.", __FUNCTION__);
					goto cleanup;
				}
				conn->col_info = col_info;
				conn->coli_allocated = new_alloc;
			}

			/* Allocating new COL_INFO object. */
			MYLOG(0, "PARSE: malloc at conn->col_info[%d]\n", conn->ntables);
			coli = conn->col_info[conn->ntables] = (COL_INFO *) malloc(sizeof(COL_INFO));
		}
		if (!coli)
		{
			if (stmt)
				SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "PGAPI_AllocStmt failed in parse_statement for col_info(2).", __FUNCTION__);
			goto cleanup;
		}
		col_info_initialize(coli);

		coli->refcnt++; /* Counting one reference to coli object from connection COL_INFO cache table. */
		coli->result = res;
		if (res && QR_get_num_cached_tuples(res) > 0)
		{
			int num_tuples = QR_get_num_cached_tuples(res);
			int i;

			if (!greloid)
				greloid = (OID) strtoul(QR_get_value_backend_text(res, 0, COLUMNS_TABLE_OID), NULL, 10);
			if (!wti->table_oid)
				wti->table_oid = greloid;
			if (NAME_IS_NULL(wti->schema_name))
				STR_TO_NAME(wti->schema_name,
					QR_get_value_backend_text(res, 0, COLUMNS_SCHEMA_NAME));
			if (NAME_IS_NULL(wti->table_name))
				STR_TO_NAME(wti->table_name,
					QR_get_value_backend_text(res, 0, COLUMNS_TABLE_NAME));
			for (i = 0; i < num_tuples; i++)
			{
				if (NULL != QR_get_value_backend_text(res, 0, COLUMNS_TABLE_INFO))
				{
					coli->table_info = QR_get_value_backend_int(res, 0, COLUMNS_TABLE_INFO, NULL);
					break;
				}
			}
		}
MYLOG(DETAIL_LOG_LEVEL, "#2 %p->table_name=%s(%u)\n", wti, PRINT_NAME(wti->table_name), wti->table_oid);
		/*
		 * Store the table name and the SQLColumns result
		 * structure
		 */
		if (NAME_IS_VALID(wti->schema_name))
		{
			NAME_TO_NAME(coli->schema_name,  wti->schema_name);
		}
		else
			NULL_THE_NAME(coli->schema_name);
		NAME_TO_NAME(coli->table_name, wti->table_name);
		coli->table_oid = wti->table_oid;

		/*
		 * The connection will now free the result structures, so
		 * make sure that the statement doesn't free it
		 */
		SC_init_Result(col_stmt);

		if (!coli_exist)
			conn->ntables++;

if (res && QR_get_num_cached_tuples(res) > 0)
MYLOG(DETAIL_LOG_LEVEL, "oid item == %s\n", (const char *) QR_get_value_backend_text(res, 0, 3));

		MYLOG(0, "Created col_info table='%s', ntables=%d\n", PRINT_NAME(wti->table_name), conn->ntables);
		/* Associate a table from the statement with a SQLColumn info */
		found = TRUE;
		if (wti->col_info)
		{
			/* wti also has reference to COL_INFO object, so we must release it. */
MYLOG(0, "!!!refcnt %p:%d -> %d\n", wti->col_info, wti->col_info->refcnt, wti->col_info->refcnt - 1);
			wti->col_info->refcnt--;
			if (wti->col_info->refcnt <= 0)
			{
				free_col_info_contents(wti->col_info);
				free(wti->col_info);
			}
		}
		coli->refcnt++; /* Counting another one reference to coli object from TABLE_INFO wti object. */
		wti->col_info = coli;
	}
cleanup:
	if (hcol_stmt)
		PGAPI_FreeStmt(hcol_stmt, SQL_DROP);
	return found;
}

BOOL getCOLIfromTI(const char *func, ConnectionClass *conn, StatementClass *stmt, const OID reloid, TABLE_INFO **pti)
{
	BOOL	colatt = FALSE, found = FALSE;
	OID	greloid = reloid;
	TABLE_INFO	*wti = *pti;
	COL_INFO	*coli;
	int		entered = 0;

MYLOG(DETAIL_LOG_LEVEL, "entering reloid=%u ti=%p\n", reloid, wti);
	if (!conn)
		conn = SC_get_conn(stmt);
	if (!wti)	/* SQLColAttribute case */
	{
		int	i;

		if (0 == greloid)
			return FALSE;
		if (!stmt)
			return FALSE;
		colatt = TRUE;
		for (i = 0; i < stmt->ntab; i++)
		{
			if (stmt->ti[i]->table_oid == greloid)
			{
				wti = stmt->ti[i];
				break;
			}
		}
		if (!wti)
		{
MYLOG(DETAIL_LOG_LEVEL, "before increaseNtab\n");
			if (!increaseNtab(stmt, func))
				return FALSE;
			wti = stmt->ti[stmt->ntab - 1];
			wti->table_oid = greloid;
		}
		*pti = wti;
	}
	/*
	 * The column info cache (conn->col_info, ntables and the refcnt of
	 * each entry) belongs to the connection, and statements of other
	 * threads look up, add, recycle and free its entries. It is read and
	 * changed only under the connection lock, up to the return.
	 */
	ENTER_INNER_CONN_CS(conn, entered);
MYLOG(DETAIL_LOG_LEVEL, "fi=%p greloid=%d col_info=%p\n", wti, greloid, wti->col_info);
	if (0 == greloid)
		greloid = wti->table_oid;
	if (NULL != wti->col_info)
	{
		found = TRUE;
		goto cleanup;
	}
	if (greloid != 0)
	{
		int	colidx;

		for (colidx = 0; colidx < conn->ntables; colidx++)
		{
			if (!conn->col_info[colidx]->stale &&
			    conn->col_info[colidx]->table_oid == greloid)
			{
				MYLOG(0, "FOUND col_info table=%ul\n", greloid);
				found = TRUE;
				wti->col_info = conn->col_info[colidx];
				wti->col_info->refcnt++;
				break;
			}
		}
	}
	else
	{
		if (!getCOLIfromTable(conn, stmt, &wti->schema_name, wti->table_name, &coli))
		{
			if (stmt)
			{
				SC_set_parse_status(stmt, STMT_PARSE_FATAL);
				SC_set_error(stmt, STMT_EXEC_ERROR, "Table not found", func);
				SC_reset_updatable(stmt);
			}
			goto leave;
		}
		else if (NULL != coli)
		{
			found = TRUE;
			coli->refcnt++;
			wti->col_info = coli;
		}
	}
	if (found)
		goto cleanup;
	else if (0 != greloid || NAME_IS_VALID(wti->table_name))
		found = getColumnsInfo(conn, wti, greloid, stmt);
cleanup:
	if (found)
	{
		QResultClass	*res = wti->col_info->result;

		if (res && QR_get_num_cached_tuples(res) > 0)
		{
			if (!greloid)
				greloid = (OID) strtoul(QR_get_value_backend_text(res, 0, COLUMNS_TABLE_OID), NULL, 10);
			if (!wti->table_oid)
				wti->table_oid = greloid;
			if (NAME_IS_NULL(wti->schema_name))
				STR_TO_NAME(wti->schema_name,
					QR_get_value_backend_text(res, 0, COLUMNS_SCHEMA_NAME));
			if (NAME_IS_NULL(wti->table_name))
				STR_TO_NAME(wti->table_name,
					QR_get_value_backend_text(res, 0, COLUMNS_TABLE_NAME));
		}
MYLOG(DETAIL_LOG_LEVEL, "#1 %p->table_name=%s(%u)\n", wti, PRINT_NAME(wti->table_name), wti->table_oid);
		if (colatt /* SQLColAttribute case */
		    && 0 == (wti->flags & TI_COLATTRIBUTE))
		{
			if (stmt)
				ColAttSet(stmt, wti);
		}
		wti->col_info->acc_time = SC_get_time(stmt);
	}
	else if (!colatt && stmt)
		SC_set_parse_status(stmt, STMT_PARSE_FATAL);
leave:
	CLEANUP_FUNC_CONN_CS(entered, conn);
MYLOG(DETAIL_LOG_LEVEL, "leaving returns %d\n", found);
	return found;
}

SQLRETURN
SC_set_SS_columnkey(StatementClass *stmt)
{
	IRDFields	*irdflds = SC_get_IRDF(stmt);
	FIELD_INFO	**fi = irdflds->fi, *tfi;
	size_t		nfields = irdflds->nfields;
	HSTMT		pstmt = NULL;
	SQLRETURN	ret = SQL_SUCCESS;
	BOOL		contains_key = FALSE;
	int		i;

MYLOG(DETAIL_LOG_LEVEL, "entering fields=" FORMAT_SIZE_T " ntab=%d\n", nfields, stmt->ntab);
	if (!fi)		return ret;
	if (0 >= nfields)	return ret;
	for (i = 0; i < stmt->ntab; i++)
	{
		TABLE_INFO	**ti = stmt->ti, *oneti;
		ConnectionClass *conn = SC_get_conn(stmt);
		OID	internal_asis_type = SQL_C_CHAR;
		char		keycolnam[COLUMN_NAME_STORAGE_LEN + 1];
		SQLLEN		keycollen;

		ret = PGAPI_AllocStmt(conn, &pstmt, 0);
		if (!SQL_SUCCEEDED(ret))
			return ret;
		/* the application's SQL_ATTR_QUERY_TIMEOUT applies to the query too */
		((StatementClass *) pstmt)->options.stmt_timeout =
			stmt->options.stmt_timeout;
		SC_set_rb_owner((StatementClass *) pstmt, stmt);
		oneti = ti[i];
		ret = PGAPI_PrimaryKeys(pstmt, NULL, 0, NULL, 0, NULL, 0, oneti->table_oid);
		if (!SQL_SUCCEEDED(ret))
			goto cleanup;
#ifdef	UNICODE_SUPPORT
		if (CC_is_in_unicode_driver(conn))
			internal_asis_type = INTERNAL_ASIS_TYPE;
#endif /* UNICODE_SUPPORT */
		ret = PGAPI_BindCol(pstmt, 4, internal_asis_type, keycolnam,
							sizeof(keycolnam), &keycollen);
		if (!SQL_SUCCEEDED(ret))
			goto cleanup;
		contains_key = TRUE;
		ret = PGAPI_Fetch(pstmt);
		while (SQL_SUCCEEDED(ret))
		{
			int	i;	// different from i of outer loop

			for (i = 0; i < nfields; i++)
			{
				if (tfi = fi[i], NULL == tfi)
					continue;
				if (!FI_is_applicable(tfi))
					continue;
				if (oneti == tfi->ti &&
				    strcmp(keycolnam, SAFE_NAME(tfi->column_name)) == 0)
				{
MYLOG(DETAIL_LOG_LEVEL, "key %s found at %p\n", keycolnam, fi + i);
					tfi->columnkey = TRUE;
					break;
				}
			}
			if (i >= nfields)
			{
				MYLOG(0, "%s not found\n", keycolnam);
				break;
			}
			ret = PGAPI_Fetch(pstmt);
		}
		if (SQL_SUCCEEDED(ret))
			contains_key = FALSE;
		else if (SQL_NO_DATA_FOUND != ret)
			goto cleanup;
		ret = SQL_SUCCESS;
		/*
		 * Each table gets a statement of its own, so free this one before
		 * the next pass allocates another. cleanup frees only the one an
		 * error leaves.
		 */
		PGAPI_FreeStmt(pstmt, SQL_DROP);
		pstmt = NULL;
	}
MYLOG(DETAIL_LOG_LEVEL, "contains_key=%d\n", contains_key);
	for (i = 0; i < nfields; i++)
	{
		if (tfi = fi[i], NULL == tfi)
			continue;
		if (!FI_is_applicable(tfi))
			continue;
		if (!contains_key || tfi->columnkey < 0)
			tfi->columnkey = FALSE;
	}
cleanup:
	if (pstmt)
		PGAPI_FreeStmt(pstmt, SQL_DROP);
	return ret;
}

static BOOL include_alias_wo_as(const char *token, const char *btoken)
{
MYLOG(0, "alias ? token=%s btoken=%s\n", token, btoken);
	if ('\0' == btoken[0])
		return FALSE;
	else if (0 == stricmp(")", token))
		return FALSE;
	else if (0 == stricmp("as", btoken) ||
		 0 == stricmp("and", btoken) ||
		 0 == stricmp("or", btoken) ||
		 0 == stricmp("not", btoken) ||
		 0 == stricmp(",", btoken))
		return FALSE;
	else
	{
		CSTR ops = "+-*/%^|!@&#~<>=.";
		const char *cptr, *optr;

		for (cptr = btoken; *cptr; cptr++)
		{
			for (optr = ops; *optr; optr++)
			{
				if (*optr != *cptr)
					return TRUE;
			}
		}
	}

	return FALSE;
}

static char *insert_as_to_the_statement(char *stmt, const char **pptr, const char **ptr)
{
	size_t	stsize = strlen(stmt), ppos = *pptr - stmt, remsize = stsize - ppos;
	const int  ins_size = 3;
	char	*newstmt = realloc(stmt, stsize + ins_size + 1);

	if (newstmt)
	{
		char	*sptr = newstmt + ppos;
		memmove(sptr + ins_size, sptr, remsize + 1);
		sptr[0] = 'a';
		sptr[1] = 's';
		sptr[2] = ' ';
		*ptr = sptr + (*ptr - *pptr) + ins_size;
		*pptr = sptr + ins_size;
	}

	return newstmt;
}

#define	TOKEN_SIZE	256
static char
parse_the_statement(StatementClass *stmt, BOOL check_hasoids, BOOL sqlsvr_check)
{
	CSTR		func = "parse_the_statement";
	char		delimdsp[2], token[TOKEN_SIZE], stoken[TOKEN_SIZE], btoken[TOKEN_SIZE];
	char		delim,
				quote,
				dquote,
				uescape,
				numeric,
				unquoted;
	const char *ptr;
	const char *pptr = NULL;
	char		in_select = FALSE,
				in_distinct = FALSE,
				in_on = FALSE,
				in_from = FALSE,
				in_where = FALSE,
				in_table = FALSE,
				out_table = TRUE;
	char		in_field = FALSE,
				in_expr = FALSE,
				in_func = FALSE,
				in_dot = FALSE,
				in_as = FALSE;
	int			j,
				i,
				k = 0,
				n,
				blevel = 0, old_blevel, subqlevel = 0,
				tbl_blevel = 0, allocated_size = -1, new_size,
				nfields;
	FIELD_INFO **fi, *wfi;
	TABLE_INFO **ti, *wti;
	char		parse = FALSE;
	po_ind_t	join_info = STMT_HAS_NO_JOIN;
	ConnectionClass *conn = SC_get_conn(stmt);
	IRDFields	*irdflds;
	BOOL		updatable = TRUE, column_has_alias = FALSE, fupdatable;
	/*
	 * a table or column name that lower_the_name() can't fold, one
	 * written with Unicode escapes, or a table with a column alias list
	 */
	BOOL		unresolved_name = FALSE;
	int		ccsc;
	/* a comma at the top level of FROM follows the previous token */
	BOOL		from_comma = FALSE;

	MYLOG(0, "entering...\n");

	if (SC_parsed_status(stmt) != STMT_PARSE_NONE)
	{
		if (check_hasoids)
			CheckPgClassInfo(stmt);
		return TRUE;
	}
	nfields = 0;
	wfi = NULL;
	wti = NULL;
	ptr = stmt->statement;
	if (sqlsvr_check)
	{
		irdflds = NULL;
		fi = NULL;
		ti = NULL;
	}
	else
	{
		SC_set_updatable(stmt, FALSE);
		irdflds = SC_get_IRDF(stmt);
		fi = irdflds->fi;
		ti = stmt->ti;

		allocated_size = irdflds->allocated;
		SC_initialize_cols_info(stmt, FALSE, TRUE);
		stmt->from_pos = -1;
		stmt->where_pos = -1;
	}
#define	return	DONT_CALL_RETURN_FROM_HERE???

	delim = '\0';
	token[0] = '\0';
	/* one encoding for the whole scan */
	ccsc = CC_get_client_encoding_code(conn);
	while (pptr = (const char *) ptr,
		   (delim != ',') ? STRCPY_FIXED(btoken, token) :
		   (btoken[0] = '\0', 0),
		   (ptr = getNextToken(ccsc, CC_get_escape(conn), stmt->statement,
							   pptr, token, sizeof(token), &delim, &quote,
							   &dquote, &uescape, &numeric)) != NULL)
	{
		unquoted = !(quote || dquote);

		/*
		 * The escapes of U&"..." are not decoded, so in the select list or
		 * the FROM clause it names a table or column the driver doesn't
		 * know.
		 */
		if (uescape && (in_select || in_from))
			unresolved_name = TRUE;

		if (delim)
		{
			delimdsp[0] = delim;
			delimdsp[1] = '\0';
		}
		else
			delimdsp[0] = '\0';
		/*
		 * Log the offset of the rest of the statement, not its text:
		 * the text, once per token, makes the log grow with the square
		 * of the statement length.
		 */
		MYLOG(0, "unquoted=%d, quote=%d, dquote=%d, numeric=%d, "
			  "delim='%s', token='%s', offset=" FORMAT_SSIZE_T "\n",
			  unquoted, quote, dquote, numeric, delimdsp, token,
			  (ssize_t) (ptr - stmt->statement));

		old_blevel = blevel;
		if (unquoted && blevel == 0)
		{
			if (in_select)
			{
				if (!stricmp(token, "distinct"))
				{
					in_distinct = TRUE;
					updatable = FALSE;

					MYLOG(0, "DISTINCT\n");
					continue;
				}
				else if (!stricmp(token, "into"))
				{
					in_select = FALSE;
					MYLOG(0, "INTO\n");
					stmt->statement_type = STMT_TYPE_CREATE;
					SC_set_parse_status(stmt, STMT_PARSE_FATAL);
					goto cleanup;
				}
				else if (!stricmp(token, "from"))
				{
					if (sqlsvr_check)
					{
						parse = TRUE;
						goto cleanup;
					}
					in_select = FALSE;
					in_from = TRUE;
					if (stmt->from_pos < 0 &&
						(!strnicmp(pptr, "from", 4)))
					{
						MYLOG(0, "First From\n");
						stmt->from_pos = pptr - stmt->statement;
					}
					else
						MYLOG(0, "FROM\n");
					continue;
				}
			} /* in_select && unquoted && blevel == 0 */
			else if ((!stricmp(token, "where") ||
				 !stricmp(token, "union") ||
				 !stricmp(token, "intersect") ||
				 !stricmp(token, "except") ||
				 !stricmp(token, "order") ||
				 !stricmp(token, "group") ||
				 !stricmp(token, "having")))
			{
				in_from = FALSE;
				in_where = TRUE;

				if (stmt->where_pos < 0)
					stmt->where_pos = pptr - stmt->statement;
				MYLOG(0, "%s...\n", token);
				if (stricmp(token, "where") &&
				    stricmp(token, "order"))
				{
					updatable = FALSE;
					break;
				}
				continue;
			}
		} /* unquoted && blevel == 0 */
		/* check the change of blevel etc */
		if (unquoted)
		{
			if (!stricmp(token, "select"))
			{
				stoken[0] = '\0';
				if (0 == blevel)
				{
					in_select = TRUE;
					MYLOG(0, "SELECT\n");
					continue;
				}
				else
				{
					MYLOG(0, "SUBSELECT\n");
					if (0 == subqlevel)
						subqlevel = blevel;
				}
			}
			else if (token[0] == '(' || token[0] == '[')
			{
				/*
				 * Brackets nest like parentheses: the commas of
				 * ARRAY[a, b] don't separate select-list fields.
				 */
				blevel++;
				MYLOG(0, "blevel++ -> %d\n", blevel);
				/* aggregate function ? */
				if ('(' == token[0] && stoken[0] && updatable && 0 == subqlevel)
				{
					if (stricmp(stoken, "count") == 0 ||
					    stricmp(stoken, "sum") == 0 ||
					    stricmp(stoken, "avg") == 0 ||
					    stricmp(stoken, "max") == 0 ||
					    stricmp(stoken, "min") == 0 ||
					    stricmp(stoken, "variance") == 0 ||
					    stricmp(stoken, "stddev") == 0)
						updatable = FALSE;
				}
			}
			else if (token[0] == ')' || token[0] == ']')
			{
				blevel--;
				MYLOG(0, "blevel-- = %d\n", blevel);
				if (blevel < subqlevel)
					subqlevel = 0;
			}
			if (blevel >= old_blevel && ',' != delim)
				STRCPY_FIXED(stoken, token);
			else
				stoken[0] = '\0';
		}
		if (in_select)
		{
MYLOG(0, "blevel=%d btoken=%s in_dot=%d in_field=%d tbname=%s\n", blevel, btoken, in_dot, in_field, wfi ? SAFE_NAME(wfi->column_alias) : "<null>");
			if (0 == blevel &&
			    sqlsvr_check &&
			    dquote &&
			    '\0' != btoken[0] &&
			    !in_dot &&
			    in_field &&
			    (!column_has_alias))
			{
				if (include_alias_wo_as(token, btoken))
				{
					char *news;

					column_has_alias = TRUE;
					if (NULL != wfi)
						STRX_TO_NAME(wfi->column_alias, token);
					news = insert_as_to_the_statement(stmt->statement, &pptr, &ptr);
					/*
					 * realloc() frees the old block when it moves it and keeps
					 * it when it fails, so the old pointer is never freed here.
					 */
					if (NULL != news)
						stmt->statement = news;
				}
			}
			if (in_expr || in_func)
			{
				/* just eat the expression */
				MYLOG(0, "in_expr=%d or func=%d\n", in_expr, in_func);

				if (blevel == 0)
				{
					if (delim == ',')
					{
						MYLOG(0, "**** Got comma in_expr/func\n");
						in_func = FALSE;
						in_expr = FALSE;
						in_field = FALSE;
					}
					else if (unquoted && !stricmp(token, "as"))
					{
						MYLOG(0, "got AS in_expr\n");
						in_func = FALSE;
						in_expr = FALSE;
						in_as = TRUE;
						in_field = TRUE;
					}
				}
				continue;
			} /* (in_expr || in_func) && in_select */

			if (in_distinct)
			{
				MYLOG(0, "in distinct\n");

				if (unquoted && !stricmp(token, "on"))
				{
					in_on = TRUE;
					MYLOG(0, "got on\n");
					continue;
				}
				if (in_on)
				{
					in_distinct = FALSE;
					in_on = FALSE;
					continue;	/* just skip the unique on field */
				}
				MYLOG(0, "done distinct\n");
				in_distinct = FALSE;
			} /* in_distinct */

			if (!in_field)
			{
				BOOL	fi_reuse = FALSE;

				/*
				 * An empty token is no column unless it was quoted: ''
				 * is a literal and a column of the result like any other.
				 */
				if (!token[0] && unquoted)
					continue;

				column_has_alias = FALSE;
				if (!sqlsvr_check)
				{
					/* if (!(irdflds->nfields % FLD_INCR)) */
					if (irdflds->nfields >= allocated_size)
					{
						MYLOG(0, "reallocing at nfld=%d\n", irdflds->nfields);
						new_size = irdflds->nfields + 1;
						if (!allocateFields(irdflds, new_size))
						{
							SC_set_parse_status(stmt, STMT_PARSE_FATAL);
							SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "PGAPI_AllocStmt failed in parse_statement for FIELD_INFO.", func);
							goto cleanup;
						}
						fi = irdflds->fi;
						allocated_size = irdflds->allocated;
					}

					wfi = fi[irdflds->nfields];
					if (NULL != wfi)
						fi_reuse = TRUE;
					else
						wfi = fi[irdflds->nfields] = (FIELD_INFO *) malloc(sizeof(FIELD_INFO));
					if (NULL == wfi)
					{
						SC_set_parse_status(stmt, STMT_PARSE_FATAL);
						SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "PGAPI_AllocStmt failed in parse_statement for FIELD_INFO(2).", func);
						goto cleanup;
					}

					/* Initialize the field info */
					FI_Constructor(wfi, fi_reuse);
					wfi->flag = FIELD_PARSING;
				}

				/* double quotes are for qualifiers */
				if (dquote && NULL != wfi)
					wfi->dquote = TRUE;

				if (quote)
				{
					if (NULL != wfi)
					{
						wfi->quote = TRUE;
						wfi->column_size = (int) strlen(token);
					}
				}
				else if (numeric)
				{
					MYLOG(0, "**** got numeric: nfld = %d\n", nfields);
					if (NULL != wfi)
						wfi->numeric = TRUE;
				}
				else if (0 == old_blevel && blevel > 0)
				{				/* expression */
					MYLOG(0, "got EXPRESSION\n");
					if (NULL != wfi)
						wfi->expr = TRUE;
					in_expr = TRUE;
					/* continue; */
				}
				else if (NULL != wfi)
				{
					STRX_TO_NAME(wfi->column_name, token);
					if (!lower_the_name(GET_NAME(wfi->column_name),
										conn, ccsc, dquote))
						unresolved_name = TRUE;
					NULL_THE_NAME(wfi->before_dot);
				}
				if (NULL != wfi)
					MYLOG(0, "got field='%s', dot='%s'\n", PRINT_NAME(wfi->column_name), PRINT_NAME(wfi->before_dot));

				if (delim == ',')
					MYLOG(0, "comma (1)\n");
				else
					in_field = TRUE;
				nfields++;
				if (NULL != irdflds)
					irdflds->nfields++;
				continue;
			} /* !in_field */

			/*
			 * We are in a field now
			 */
			if (!sqlsvr_check)
				wfi = fi[irdflds->nfields - 1];
			if (in_dot)
			{
				if (NULL != wfi)
				{
					if (NAME_IS_VALID(wfi->before_dot))
					{
						MOVE_NAME(wfi->schema_name, wfi->before_dot);
					}
					MOVE_NAME(wfi->before_dot, wfi->column_name);
					STRX_TO_NAME(wfi->column_name, token);
					if (!lower_the_name(GET_NAME(wfi->column_name),
										conn, ccsc, dquote))
						unresolved_name = TRUE;
					/* dquote tells about the column name, not its qualifier */
					wfi->dquote = dquote;
				}

				if (delim == ',')
				{
					MYLOG(0, "in_dot: got comma\n");
					in_field = FALSE;
				}
				in_dot = FALSE;
				continue;
			}

			if (in_as)
			{
				column_has_alias = TRUE;
				if (NULL != wfi)
				{
					STRX_TO_NAME(wfi->column_alias, token);
					MYLOG(0, "alias for field '%s' is '%s'\n", PRINT_NAME(wfi->column_name), PRINT_NAME(wfi->column_alias));
				}
				in_as = FALSE;
				in_field = FALSE;

				if (delim == ',')
					MYLOG(0, "comma(2)\n");
				continue;
			}

			/* Function */
			if (0 == old_blevel && blevel > 0)
			{
				in_dot = FALSE;
				in_func = TRUE;
				if (NULL != wfi)
				{
					wfi->func = TRUE;

					/*
					 * name will have the function name -- maybe useful some
					 * day
					 */
					MYLOG(0, "**** got function = '%s'\n", PRINT_NAME(wfi->column_name));
				}
				continue;
			}

			if (unquoted && token[0] == '.')
			{
				in_dot = TRUE;
				MYLOG(0, "got dot\n");
				continue;
			}

			in_dot = FALSE;
			if (unquoted && !stricmp(token, "as"))
			{
				in_as = TRUE;
				MYLOG(0, "got AS\n");
				continue;
			}

			/* otherwise, it's probably an expression */
			if (!column_has_alias)
			{
				in_expr = TRUE;
				if (NULL != wfi)
				{
					wfi->expr = TRUE;
					NULL_THE_NAME(wfi->column_name);
					wfi->column_size = 0;
				}
				MYLOG(0, "*** setting expression\n");
			}
			else
				MYLOG(0, "*** may be an alias for a field\n");
			if (0 == blevel && ',' == delim)
			{
				in_expr = in_func = in_field = FALSE;
			}
		} /* in_select end */

		/*
		 * Delimiters and keywords are only recognized outside quotes;
		 * a quoted identifier may well start with ';' or ','.
		 */
		if (in_from || in_where)
		{
			if (unquoted && token[0] == ';') /* end of the first command */
			{
				in_select = in_from = in_where = in_table = FALSE;
				break;
			}
		}
		if (in_from)
		{
			/*
			 * getNextToken() never returns a comma, only reports it as
			 * the delimiter of the token before it. At the top level it
			 * ends the FROM item whatever that token is: a name, an
			 * alias, or the ')' of a function call, of a subquery or of
			 * a column alias list. The next token starts a new item and
			 * must not be taken for the alias of this one.
			 */
			if (from_comma)
			{
				in_table = FALSE;
				out_table = TRUE;
			}
			from_comma = (0 == blevel && ',' == delim);
			if ('\0' == token[0])
				continue;
			if (unquoted && ',' == token[0])
			{
				out_table = TRUE;
				continue;
			}
			if (out_table && !in_table) /* new table */
			{
				BOOL	is_table_name, is_subquery;

				in_dot = FALSE;
				join_info = STMT_HAS_NO_JOIN;
				if (!dquote)
				{
					if (token[0] == '(' ||
					    token[0] == ')')
						continue;
					/*
					 * ONLY and LATERAL are reserved words which may
					 * precede a table reference; they are not its name.
					 * The positioned statements don't carry ONLY, so
					 * such a cursor stays read-only.
					 */
					if (stricmp(token, "only") == 0 ||
					    stricmp(token, "lateral") == 0)
					{
						updatable = FALSE;
						continue;
					}
				}

				if (sqlsvr_check)
					wti = NULL;
				else
				{
					if (!increaseNtab(stmt, func))
					{
						SC_set_parse_status(stmt, STMT_PARSE_FATAL);
						goto cleanup;
					}

					ti = stmt->ti;
					wti = ti[stmt->ntab - 1];
				}
				is_table_name = TRUE;
				is_subquery = FALSE;
				if (!dquote && 0 == stricmp(token, "select"))
				{
					MYLOG(0, "got subquery lvl=%d\n", blevel);
					is_table_name = FALSE;
					is_subquery = TRUE;
				}
				else if ('(' == ptr[0])
				{
					MYLOG(0, "got srf? = '%s'\n", token);
					is_table_name = FALSE;
				}
				/*
				 * ROWS FROM (...) calls functions. FROM is a reserved
				 * word, so it is never the alias of a table named rows.
				 */
				else if (!dquote && 0 == stricmp(token, "rows") &&
						 0 == strnicmp(ptr, "from", 4) &&
						 !isalnum((UCHAR) ptr[4]) && '_' != ptr[4] &&
						 '$' != ptr[4] && (UCHAR) ptr[4] < 0x80)
				{
					MYLOG(0, "got ROWS FROM\n");
					is_table_name = FALSE;
				}
				if (NULL != wti)
				{
					if (is_table_name)
					{
						STRX_TO_NAME(wti->table_name, token);
						if (!lower_the_name(GET_NAME(wti->table_name),
											conn, ccsc, dquote))
							unresolved_name = TRUE;
						MYLOG(0, "got table = '%s'\n", PRINT_NAME(wti->table_name));
					}
					else
					{
						NULL_THE_NAME(wti->table_name);
						TI_no_updatable(wti);
					}
				}

				if (0 == blevel && delim == ',')
				{
					out_table = TRUE;
					MYLOG(0, "more than 1 tables\n");
				}
				else
				{
					out_table = FALSE;
					in_table = TRUE;
					if (is_subquery)
						tbl_blevel = blevel - 1;
					else
						tbl_blevel = blevel;
				}
				continue;
			}
			if (blevel > tbl_blevel)
				continue;
			/* out_table is FALSE here */
			if (!dquote && !in_dot)
			{
				if (')' == token[0])
					continue;
				if (stricmp(token, "LEFT") == 0 ||
					stricmp(token, "RIGHT") == 0 ||
					stricmp(token, "OUTER") == 0 ||
					stricmp(token, "FULL") == 0)
				{
					join_info = STMT_HAS_OUTER_JOIN;
					in_table = FALSE;
					continue;
				}
				else if (stricmp(token, "INNER") == 0 ||
						 stricmp(token, "CROSS") == 0)
				{
					join_info = STMT_HAS_INNER_JOIN;
					in_table = FALSE;
					continue;
				}
				else if (stricmp(token, "JOIN") == 0)
				{
					in_table = FALSE;
					out_table = TRUE;
					if (join_info == STMT_HAS_OUTER_JOIN)
					{
						SC_set_outer_join(stmt);
					}
					else
					{
						SC_set_inner_join(stmt);
					}
					join_info = STMT_HAS_NO_JOIN;
					continue;
				}
			}
			join_info = STMT_HAS_NO_JOIN;
			if (in_table)
			{
				if (!sqlsvr_check)
					wti = ti[stmt->ntab - 1];
				if (in_dot)
				{
					/*
					 * wti is NULL with sqlsvr_check. wfi is NULL when the
					 * select list is empty, and the table still needs its
					 * schema then.
					 */
					if (NULL != wti)
					{
						MOVE_NAME(wti->schema_name, wti->table_name);
						STRX_TO_NAME(wti->table_name, token);
						if (!lower_the_name(GET_NAME(wti->table_name),
											conn, ccsc, dquote))
							unresolved_name = TRUE;
						/* schema.function() names a function, not a table */
						if ('(' == ptr[0])
						{
							MYLOG(0, "got srf? = '%s'\n", token);
							NULL_THE_NAME(wti->schema_name);
							NULL_THE_NAME(wti->table_name);
							TI_no_updatable(wti);
						}
					}
					in_dot = FALSE;
					continue;
				}
				if (unquoted && strcmp(token, ".") == 0)
				{
					in_dot = TRUE;
					continue;
				}
				if (dquote || stricmp(token, "as"))
				{
					if (!dquote)
					{
						if (stricmp(token, "ON") == 0)
						{
							in_table = FALSE;
							continue;
						}
					}
					if (NULL != wti)
					{
						STRX_TO_NAME(wti->table_alias, token);
						MYLOG(0, "alias for table '%s' is '%s'\n", PRINT_NAME(wti->table_name), PRINT_NAME(wti->table_alias));
					}
					/*
					 * A column alias list, as in t x(k, c), renames the
					 * columns of the table in order, so a name in the
					 * select list is not the column of that name. USING
					 * is not an alias, and its list names join columns.
					 */
					if ('(' == ptr[0] && (dquote || stricmp(token, "using")))
						unresolved_name = TRUE;
					in_table = FALSE;
					if (delim == ',')
					{
						out_table = TRUE;
						MYLOG(0, "more than 1 tables\n");
					}
				}
			}
		} /* in_from */
	}

	/*
	 * Resolve any possible field names with tables
	 */

	parse = TRUE;
	if (sqlsvr_check)
		goto cleanup;

	/* Resolve field names with tables */
	for (i = 0; i < (int) irdflds->nfields; i++)
	{
		wfi = fi[i];
		if (wfi->func || wfi->expr || wfi->numeric)
		{
			wfi->ti = NULL;
			wfi->columntype = wfi->basetype = (OID) 0;
			parse = FALSE;
			continue;
		}
		else if (wfi->quote)
		{						/* handle as text */
			wfi->ti = NULL;

			/*
			 * wfi->type = PG_TYPE_TEXT; wfi->column_size = 0; the
			 * following may be better
			 */
			wfi->basetype = PG_TYPE_UNKNOWN;
			if (wfi->column_size == 0)
			{
				wfi->basetype = PG_TYPE_VARCHAR;
				wfi->column_size = 254;
			}
			wfi->length = wfi->column_size;
			continue;
		}
		/* field name contains the schema name */
		else if (NAME_IS_VALID(wfi->schema_name))
		{
			int	matchidx = -1;

			for (k = 0; k < stmt->ntab; k++)
			{
				wti = ti[k];
				if (!NAMEICMP(wti->table_name, wfi->before_dot))
				{
					if (!NAMEICMP(wti->schema_name, wfi->schema_name))
					{
						wfi->ti = wti;
						break;
					}
					else if (NAME_IS_NULL(wti->schema_name))
					{
						if (matchidx < 0)
							matchidx = k;
						else
						{
							SC_set_parse_status(stmt, STMT_PARSE_FATAL);
							SC_set_error(stmt, STMT_EXEC_ERROR, "duplicated Table name", func);
							SC_reset_updatable(stmt);
							goto cleanup;
						}
					}
				}
			}
			if (matchidx >= 0)
				wfi->ti = ti[matchidx];
		}
		/* it's a dot, resolve to table or alias */
		else if (NAME_IS_VALID(wfi->before_dot))
		{
			for (k = 0; k < stmt->ntab; k++)
			{
				wti = ti[k];
				if (!NAMEICMP(wti->table_alias, wfi->before_dot))
				{
					wfi->ti = wti;
					break;
				}
				else if (!NAMEICMP(wti->table_name, wfi->before_dot))
				{
					wfi->ti = wti;
					break;
				}
			}
		}
		else if (stmt->ntab == 1)
			wfi->ti = ti[0];
	}

	MYLOG(0, "--------------------------------------------\n");
	MYLOG(0, "nfld=%d, ntab=%d\n", irdflds->nfields, stmt->ntab);
	/*
	 * A name the server reads differently, or a column renamed by an alias
	 * list, can be another table or column, so the parse must not look any
	 * table up.
	 */
	if (0 == stmt->ntab || unresolved_name)
	{
		SC_set_parse_status(stmt, STMT_PARSE_FATAL);
		goto cleanup;
	}

	for (i = 0; i < (int) irdflds->nfields; i++)
	{
		wfi = fi[i];
		MYLOG(0, "Field %d:  expr=%d, func=%d, quote=%d, dquote=%d, numeric=%d, name='%s', alias='%s', dot='%s'\n", i, wfi->expr, wfi->func, wfi->quote, wfi->dquote, wfi->numeric, PRINT_NAME(wfi->column_name), PRINT_NAME(wfi->column_alias), PRINT_NAME(wfi->before_dot));
		if (wfi->ti)
			MYLOG(0, "     ----> table_name='%s', table_alias='%s'\n", PRINT_NAME(wfi->ti->table_name), PRINT_NAME(wfi->ti->table_alias));
	}

	for (i = 0; i < stmt->ntab; i++)
	{
		wti = ti[i];
		MYLOG(0, "Table %d: name='%s', alias='%s'\n", i, PRINT_NAME(wti->table_name), PRINT_NAME(wti->table_alias));
	}

	/*
	 * Now save the SQLColumns Info for the parse tables
	 */

	/* Call SQLColumns for each table and store the result */
	if (stmt->ntab > 1)
		updatable = FALSE;
	else if (stmt->from_pos < 0)
		updatable = FALSE;
	for (i = 0; i < stmt->ntab; i++)
	{
		/* See if already got it */
		wti = ti[i];

		if (!getCOLIfromTI(func, NULL, stmt, 0, &wti))
			break;
	}
	if (STMT_PARSE_FATAL == SC_parsed_status(stmt))
	{
		goto cleanup;
	}

	MYLOG(0, "Done PG_Columns\n");

	/*
	 * Now resolve the fields to point to column info
	 */
	for (i = 0; i < (int) irdflds->nfields;)
	{
		wfi = fi[i];
		if (wfi->ti)
			fupdatable = updatable && TI_is_updatable(wfi->ti);
		else
			fupdatable = FALSE;
		wfi->updatable = fupdatable;
		/* Dont worry about functions or quotes */
		if (wfi->func || wfi->quote || wfi->numeric)
		{
			wfi->updatable = FALSE;
			i++;
			continue;
		}

		/* Stars get expanded to all fields in the table; "*..." is a column */
		else if (!wfi->dquote && SAFE_NAME(wfi->column_name)[0] == '*')
		{
			char		do_all_tables;
			int			total_cols,
						cols,
						increased_cols;

			MYLOG(0, "expanding field %d\n", i);

			total_cols = 0;

			if (wfi->ti)		/* The star represents only the qualified
								 * table */
				total_cols = (int) QR_get_num_cached_tuples(wfi->ti->col_info->result);

			else
			{	/* The star represents all tables */
				/*
				 * Calculate the total number of columns after expansion.
				 * It needn't be exact once it is over SHRT_MAX, and
				 * stopping there keeps the int from overflowing.
				 */
				for (k = 0; k < stmt->ntab && total_cols <= SHRT_MAX; k++)
					total_cols += (int) QR_get_num_cached_tuples(ti[k]->col_info->result);
			}
			increased_cols = total_cols - 1;

			/* Allocate some more field pointers if necessary */
			new_size = irdflds->nfields + increased_cols;

			/*
			 * SQLNumResultCols() reports the number of result columns
			 * in a SQLSMALLINT. A parse that gives more fields fails
			 * before they are allocated, and the statement is left to
			 * the server.
			 */
			if (new_size > SHRT_MAX)
			{
				SC_set_parse_status(stmt, STMT_PARSE_FATAL);
				goto cleanup;
			}

			MYLOG(0, "k=%d, increased_cols=%d, allocated_size=%d, new_size=%d\n", k, increased_cols, allocated_size, new_size);

			if (new_size > allocated_size)
			{
				int	new_alloc = new_size;

				MYLOG(0, "need more cols: new_alloc = %d\n", new_alloc);
				if (!allocateFields(irdflds, new_alloc))
				{
					SC_set_parse_status(stmt, STMT_PARSE_FATAL);
					goto cleanup;
				}
				fi = irdflds->fi;
				allocated_size = irdflds->allocated;
			}

			/*
			 * copy any other fields (if there are any) up past the
			 * expansion, logged in one line: a line for each field
			 * moved, for each star, makes the log grow with the square
			 * of the number of stars.
			 */
			MYLOG(0, "moving fields after %d by %d\n", i, increased_cols);
			for (j = irdflds->nfields - 1; j > i; j--)
				fi[increased_cols + j] = fi[j];
			MYLOG(0, "done copying fields\n");

			/* Set the new number of fields */
			irdflds->nfields += increased_cols;
			MYLOG(0, "irdflds->nfields now at %d\n", irdflds->nfields);


			/* copy the new field info */
			do_all_tables = (wfi->ti ? FALSE : TRUE);
			wfi = NULL;

			for (k = 0; k < (do_all_tables ? stmt->ntab : 1); k++)
			{
				TABLE_INFO *the_ti = do_all_tables ? ti[k] : fi[i]->ti;

				cols = (int) QR_get_num_cached_tuples(the_ti->col_info->result);

				for (n = 0; n < cols; n++)
				{
					FIELD_INFO	*afi;
					BOOL		reuse = TRUE;

					MYLOG(0, "creating field info: n=%d\n", n);
					/* skip malloc (already did it for the Star) */
					if (k > 0 || n > 0)
					{
						MYLOG(0, "allocating field info at %d\n", n + i);
						fi[n + i] = (FIELD_INFO *) malloc(sizeof(FIELD_INFO));
						if (fi[n + i] == NULL)
						{
							SC_set_parse_status(stmt, STMT_PARSE_FATAL);
							goto cleanup;
						}
						reuse = FALSE;
					}
					afi = fi[n + i];
					/* Initialize the new space (or the * field) */
					FI_Constructor(afi, reuse);
					afi->ti = the_ti;

					MYLOG(0, "about to copy at %d\n", n + i);

					getColInfo(the_ti->col_info, afi, n);
					afi->updatable = fupdatable;

					MYLOG(0, "done copying\n");
				}

				i += cols;
				MYLOG(0, "i now at %d\n", i);
			}
		}

		/*
		 * We either know which table the field was in because it was
		 * qualified with a table name or alias -OR- there was only 1
		 * table.
		 */
		else if (wfi->ti)
		{
			if (!searchColInfo(fi[i]->ti->col_info, wfi))
			{
				parse = FALSE;
				wfi->updatable = FALSE;
			}
			i++;
		}

		/* Don't know the table -- search all tables in "from" list */
		else
		{
			for (k = 0; k < stmt->ntab; k++)
			{
				if (searchColInfo(ti[k]->col_info, wfi))
				{
					wfi->ti = ti[k];	/* now know the table */
					break;
				}
			}
			if (k >= stmt->ntab)
			{
				parse = FALSE;
				wfi->updatable = FALSE;
			}
			i++;
		}
	}

	if (check_hasoids && updatable)
		CheckPgClassInfo(stmt);
	SC_set_parse_status(stmt, parse ? STMT_PARSE_COMPLETE : STMT_PARSE_INCOMPLETE);
	for (i = 0; i < (int) irdflds->nfields; i++)
	{
		wfi = fi[i];
		wfi->flag &= ~FIELD_PARSING;
		if (0 != wfi->columntype || 0 != wfi->basetype)
			wfi->flag |= FIELD_PARSED_OK;
	}

	if (updatable)
	{
		if (stmt->ntab > 1)
			updatable = FALSE;
	}
	SC_set_updatable(stmt, updatable);
cleanup:
#undef	return
	if (!sqlsvr_check && STMT_PARSE_FATAL == SC_parsed_status(stmt))
	{
		SC_initialize_cols_info(stmt, FALSE, FALSE);
		parse = FALSE;
	}

	MYLOG(0, "laving parse=%d, parse_status=%d\n", parse, SC_parsed_status(stmt));
	return parse;
}

char
parse_statement(StatementClass *stmt, BOOL check_hasoids)
{
	return parse_the_statement(stmt, check_hasoids, FALSE);
}

char
parse_sqlsvr(StatementClass *stmt)
{
	return parse_the_statement(stmt, FALSE, TRUE);
}
