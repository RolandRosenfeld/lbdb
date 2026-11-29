/*
 *  Copyright (C) 1998-2000  Thomas Roessler <roessler@guug.de>
 *  Copyright (C) 2000-2025  Roland Rosenfeld <roland@spinnaker.de>
 *
 *  This program is free software; you can redistribute
 *  it and/or modify it under the terms of the GNU
 *  General Public License as published by the Free
 *  Software Foundation; either version 2 of the License,
 *  or (at your option) any later version.
 *
 *  This program is distributed in the hope that it will
 *  be useful, but WITHOUT ANY WARRANTY; without even the
 *  implied warranty of MERCHANTABILITY or FITNESS FOR A
 *  PARTICULAR PURPOSE.  See the GNU General Public
 *  License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, see <https://www.gnu.org/licenses/>.
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "helpers.h"
#include "rfc822.h"
#include "rfc2047.h"

#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif

#define MAXHDRS 21
 /* max personal length in bytes */
#define MAX_PERSONAL_LENGTH 70
/* upper bound for a single accumulated header value */
#define MAX_HEADER_LENGTH (1024 * 1024)
struct header
{
  char *tag;
  char *value;
  size_t len;
  size_t taglen;
};

struct header hdr[MAXHDRS] =
{
  { "to:",		NULL, 0,  3 },
  { "from:",		NULL, 0,  5 },
  { "cc:",		NULL, 0,  3 },
  { "resent-from:",	NULL, 0, 12 },
  { "resent-to:",	NULL, 0, 10 },
  { NULL, 		NULL, 0,  0 }
};

void chop(struct header *cur)
{
  if(cur->len && cur->value[cur->len - 1] == '\n')
    cur->value[--cur->len] = '\0';
}

static FILE *out;

/*
 * Print a value for the tab-separated m_inmail database.  Header values
 * are attacker controlled, so tabs, newlines and other control characters
 * must never reach the database: they would create extra fields or rows.
 */
static void print_db_field(const char *s)
{
  const unsigned char *p = (const unsigned char *) s;

  for(; *p; p++)
  {
    if(*p == '\t' || *p == '\n' || *p == '\r')
      fputc(' ', out);
    else if(*p < 0x20 || *p == 0x7f)
      fputc('?', out);
    else
      fputc(*p, out);
  }
}

int writeout(struct header *h, const char *datefmt, 
	     unsigned char create_real_name)
{
  int rv = 0;
  ADDRESS *addr, *p;
  time_t timep;
  char timebuf[256];
  char *c;

  if(!h->value)
    return 0;
  
  addr = rfc822_parse_adrlist(NULL, h->value);
  time(&timep);

  rfc2047_decode_adrlist(addr);
  for(p = addr; p; p = p->next)
  {
    if(create_real_name == 1 
       && (!p->personal || !*p->personal)
       && p->mailbox)
    {
      if(p->personal)
	FREE(p->personal);
      p->personal = safe_strdup(p->mailbox);
      if(p->personal && (c=strchr(p->personal, '@')))
	*c='\0';
    }
    if(!p->group && p->mailbox && *p->mailbox && p->personal)
    {
      const char end[] = "...";

      if(p->personal && strlen(p->personal) > MAX_PERSONAL_LENGTH)
	strcpy(p->personal + MAX_PERSONAL_LENGTH - strlen(end), end);

      if ((c=strchr(p->mailbox,'@')))
	for(c++; *c; c++)
	  *c=tolower((unsigned char)*c);

      {
	struct tm *lt = localtime(&timep);

	if(!lt || strftime(timebuf, sizeof(timebuf), datefmt, lt) == 0)
	  timebuf[0] = '\0';
      }
      print_db_field(p->mailbox);
      fputc('\t', out);
      print_db_field(p->personal && *p->personal ?
		     p->personal : "no realname given");
      fputc('\t', out);
      print_db_field(timebuf);
      fputc('\n', out);

      rv = 1;
    }
  }

  rfc822_free_address(&addr);

  return rv;
}
  
int main(int argc, char* argv[])
{
  char buff[2048];
  char *t;
  int i, rv;
  int partial = 0;
  struct header *cur_hdr = NULL;
  char *datefmt = NULL;
  char *headerlist = NULL;
  char *outfile = NULL;
  char *fieldname, *next;
  char create_real_name = 0;
#ifdef HAVE_ICONV
  const char **charsetptr = &Charset;
#endif

  /* process command line arguments: */
  if (argc > 1) {
    i = 1;
    while (i < argc) {
      if (!strcmp (argv[i], "-d") && i+1 < argc) {
	datefmt = argv[++i];
      } else if (!strcmp (argv[i], "-x") && i+1 < argc) {
	headerlist = argv[++i];
#ifdef HAVE_ICONV
      } else if (!strcmp (argv[i], "-c") && i+1 < argc) {
	*charsetptr = argv[++i];
#endif
      } else if (!strcmp (argv[i], "-a")) {
	create_real_name = 1;
      } else if (!strcmp (argv[i], "-o") && i+1 < argc) {
	outfile = argv[++i];
      } else {
	fprintf (stderr, "%s: `%s' wrong parameter\n", argv[0], argv[i]);
      }
      i++;
    }
  }

  out = stdout;
  if (outfile) {
    int fd;
    struct stat st;

    fd = open (outfile, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW, 0600);
    if (fd < 0) {
      fprintf (stderr, "%s: cannot open `%s': %s\n",
	       argv[0], outfile, strerror (errno));
      return 1;
    }
    if (fstat (fd, &st) != 0 || !S_ISREG (st.st_mode)) {
      fprintf (stderr, "%s: `%s' is not a regular file\n", argv[0], outfile);
      close (fd);
      return 1;
    }
    out = fdopen (fd, "a");
    if (!out) {
      fprintf (stderr, "%s: cannot open `%s': %s\n",
	       argv[0], outfile, strerror (errno));
      close (fd);
      return 1;
    }
  }

  if (!datefmt) 
    datefmt = safe_strdup("%Y-%m-%d %H:%M");

  if (headerlist && strlen (headerlist) > 0 ) {
    fieldname = headerlist;
    i = 0;
    while ( i < MAXHDRS-1 && (next = strchr (fieldname, ':'))) {
      hdr[i].tag = safe_malloc (next - fieldname + 2);
      strncpy (hdr[i].tag, fieldname, next - fieldname);
      hdr[i].tag[next - fieldname] = ':';
      hdr[i].tag[next - fieldname + 1] = '\0';
      hdr[i].taglen = next - fieldname + 1;
      fieldname = next+1;
      i++;
    }
    
    if (i < MAXHDRS-1 && *fieldname != '\0') {
      hdr[i].tag = safe_malloc (strlen (fieldname) + 2);
      strcpy (hdr[i].tag, fieldname);
      hdr[i].tag[strlen (fieldname)] = ':';
      hdr[i].tag[strlen (fieldname) + 1] = '\0';
      hdr[i].taglen = strlen (fieldname) + 1;
      i++;
    }
    
    hdr[i].tag = NULL;	/* end of hdr list */
  }

  while(fgets(buff, sizeof(buff), stdin))
  {
    
    if(!partial && *buff == '\n')
      break;

    if(cur_hdr && (partial || *buff == ' ' || *buff == '\t'))
    {
      size_t blen = strlen(buff);

      if (cur_hdr->len >= MAX_HEADER_LENGTH)
	blen = 0;
      else if (blen > MAX_HEADER_LENGTH - cur_hdr->len)
	blen = MAX_HEADER_LENGTH - cur_hdr->len;

      if (blen > 0)
      {
	size_t nl = cur_hdr->len + blen;

	safe_realloc((void **) &cur_hdr->value, nl + 1);
	memcpy(cur_hdr->value + cur_hdr->len, buff, blen);
	cur_hdr->value[nl] = '\0';
	cur_hdr->len = nl;
	chop(cur_hdr);
      }
    }
    else if(!partial && *buff != ' ' && *buff != '\t')
    {
      cur_hdr = NULL;

      for(i = 0; hdr[i].tag; i++)
      {
	if(!strncasecmp(buff, hdr[i].tag, hdr[i].taglen))
	{
	  cur_hdr = &hdr[i];
	  break;
	}
      }
      
      if(cur_hdr)
      {
	safe_free(&cur_hdr->value);
	cur_hdr->value = safe_strdup(buff + cur_hdr->taglen);
	cur_hdr->len = cur_hdr->value ? strlen(cur_hdr->value) : 0;
	if (cur_hdr->value)
	  chop(cur_hdr);
      }
    }
    
    if(!(t = strchr(buff, '\n')))
      partial = 1;
    else
      partial = 0;
  }

  for(rv = 0, i = 0; hdr[i].tag; i++)
  {
    if(hdr[i].value)
      rv = writeout(&hdr[i], datefmt, create_real_name) || rv;
  }

  return (rv ? 0 : 1);
  
}
