// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

/*
  This code provides a minimal way to do line wrapping in C.

  strwrap() will take an input string and a desired line width and
  attempt to split it into suitable chunks.

  The result will be provided as an array of string pointers, each
  referring to the position of the first character on a line.

  It tries to be clever about whitespace and start each line at the
  beginning of a word (it will not erase whitespace in the middle of
  lines). Newlines encountered in the string will be converted into
  dummy lines of 0 width.

  How to use:
  - Prepare the text you wish to wrap
  - Call strwrap()
  - Print the result line by line
  - Free the arrays strwrap() returned

  The code was designed with the following restrictions:
  - the original string must remain unmodified
  - everything contained in a single function
  - no structs or declarations (also helps minimize cleanup)

  Realistic expectations: There is no support for wide characters. It
  has no notion of control codes or formatting markup and will treat
  these just like regular words. It doesn't really care about tabs. It
  doesn't do anything about line raggedness or hyphenation.

  This code is meant to be educational and hasn't been overly
  optimized. I could probably use char pointers instead of array
  offsets in many places. However, keeping it this way should make
  it easier to adapt for other languages.

  main() provides a small test program.

  Compile with something like: gcc strwrap.c -o strwraptest

  You may use this code in your program. Please don't distribute
  modified versions without clearly stating you have changed it.

  ulf.astrom@gmail.com / happyponyland.net, 2012-11-12
  Significantly modified by contributors to the HPCToolkit Project
*/

/*
  By default, the returned arrays may have been over-allocated
  to reduce reallocations. Define TRIM_ARRAYS to trim the returned
  arrays to size if needed.
*/
// #define TRIM_ARRAYS


#define _GNU_SOURCE

#ifdef DBG_LINE_WRAPPING
#include <stdio.h>
#endif

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>

//*************************** User Include Files ****************************

#include "line_wrapping.h"


// Resizeable buffer for wrapped lines and their lengths.
typedef struct {
  char ** line;       // array of string pointers, each pointing to a line
  int * len;          // array of ints, describing how wide the corresponding line is
  size_t n_allocated; // number of lines allocated
  size_t n_used;      // number of lines used
} strwrap_buf_t;

// Initialize a strwrap_buf_t with space for the given number of lines.
// Returns true on success, false on failure.
static bool strwrap_buf_init (strwrap_buf_t * buf, size_t numlines)
{
  char ** line;
  int * len;

  line = (char **) malloc(sizeof(char *) * numlines);
  if (line == NULL)
    return false;

  len = (int *) malloc(sizeof(int) * numlines);
  if (len == NULL)
  {
    free((void *)line);
    return false;
  }

  buf->line = line;
  buf->len = len;
  buf->n_allocated = numlines;
  buf->n_used = 0;
#ifdef DBG_LINE_WRAPPING
  printf ("strwrap_buf_init: n_allocated=%zu\n", buf->n_allocated);
#endif
  return true;
}

// Clear a strwrap_buf_t, freeing any allocated memory.
static void strwrap_buf_clear (strwrap_buf_t * buf)
{
  if (buf->line) free((void *)buf->line);
  if (buf->len) free((void *)buf->len);
  buf->line = NULL;
  buf->len = NULL;
}

// Resize a strwrap_buf_t to the given number of lines.
// Returns true on success, false on failure.
// On failure, the buffer memory is released iff free_on_fail is true.
static bool strwrap_buf_resize (strwrap_buf_t * buf, size_t numlines, bool free_on_fail)
{
  void * tmp;

  // Fail if attempting to make smaller than the number of lines in the buffer.
  if(numlines < buf->n_used)
    goto fail;

  tmp = realloc((void *)buf->line, sizeof(char *) * numlines);
  if (tmp == NULL)
    goto fail;
  buf->line = (char **) tmp;

  tmp = realloc((void *)buf->len, sizeof(int) * numlines);
  if (tmp == NULL)
    goto fail;
  buf->len = (int *) tmp;

  // All reallocations succeeded. Update allocated size.
  buf->n_allocated = numlines;
#ifdef DBG_LINE_WRAPPING
  printf ("strwrap_buf_resize: n_used=%zu, n_allocated=%zu\n", buf->n_used, buf->n_allocated);
#endif
  return true;

fail:
  // If the first realloc succeeds but the second fails, and free_on_fail is false,
  // the arrays are left in an inconsistent state with different sizes. For us, this
  // does not particularly matter: the len array returned to the user just won't be
  // trimmed properly.
  if (free_on_fail)
    strwrap_buf_clear (buf);
  return false;
}

// Append a new line and its length to the strwrap buffer.
// Returns true on success, false on failure.
// On failure, the buffer memory is released.
// Buffer memory is automatically expanded if required.
static bool strwrap_buf_add_line(strwrap_buf_t * buf, char * new_line, int new_len)
{
#if DBG_LINE_WRAPPING
  printf ("Adding line %zu: %.*s (%d)\n", buf->n_used+1, new_len, new_line, new_len);
#endif

  //Check that enough memory is allocated for the line pointers; allocate more if
  //needed.
  if (buf->n_used >= buf->n_allocated)
  {
    if (!strwrap_buf_resize(buf, buf->n_allocated*2, true))
      return false;
  }
  buf->line[buf->n_used] = new_line;
  buf->len[buf->n_used] = new_len;
  buf->n_used++;
  return true;
}

/*
  Splits s (of maximum length s_bufsize) into multiple lines of maximum width w.
  If an error occurs:
   - 0 is returned,
   - line_ret and len_ret are not unmodified.
  On success:
   - the number of lines in the wrapped string is returned,
   - line_ret will be set to an array of string pointers into s, each
     pointing to the start of a line,
   - len_ret will be set to an array of ints, each specifying how wide
     the corresponding line is,
   - the caller is responsible for releasing the line_ret and len_ret arrays.
*/
size_t strwrap(char * s, size_t s_bufsize, int w, char *** line_ret, int ** len_ret)
{
  strwrap_buf_t buf;
  int tl; /* total length of the string */
  int l; /* length of current line */
  int p; /* offset (from s) of current line */
  int close_word;
  int open_word;
  int i;

#ifdef DBG_LINE_WRAPPING
  printf ("strwrap: s=%p, s_bufsize=%zu, w=%d\n", s, s_bufsize, w);
#endif
  if (s == NULL)
    return 0;

  tl = (int)strnlen(s, s_bufsize);

  if (tl == 0 || w <= 0)
    return 0;

  /*
    Estimate an initial buffer size that should be large enough for most uses.
    If more is needed, the buffer will expand as required.
  */

#ifdef DBG_LINE_WRAPPING
#define ALLOC_FACTOR 0.3
#else
#define ALLOC_FACTOR 1.5
#endif

  const size_t initial_lines = (size_t)(tl / (double)w * ALLOC_FACTOR) + 1;
  if (!strwrap_buf_init (&buf, initial_lines))
    return 0;

  /*
    p will be an offset from the start of the string and the start of
    the current line we are processing.
  */

  p = 0;

  while (p < tl)
  {
    /* Detect initial newlines */
    if (s[p] == '\n')
    {
      l = 0;
      goto make_new_line;
    }

    /*
      Fast-forward past initial whitespace on the current line. You
      might want to comment this out if you need formatting like
      "  * Bullet point lists" and wish to preserve the spaces.
    */
    if (isspace(s[p]))
    {
      p++;
      continue;
    }

    /*
      Decide how long the current line should be. We typically want
      the line to take up the full allowed line width, but we also
      want to limit the perceived length of the final line. If the
      line width overshoots the end of the string, truncate it.
    */
    if (p + w > tl)
      w = tl - p;

    l = w;

    /*
      If the break point ends up within a word, count how many
      characters of that word fall outside the window to the right.
    */
    close_word = 0;

    while (s[p + l + close_word] != '\0' && !isspace(s[p + l + close_word]))
      close_word++;

    /*
      Now backtrack from the break point until we find some
      whitespace. Keep track of how many characters we traverse.
    */
    open_word = 0;

    while (s[p + l] != '\0' && !isspace(s[p + l]))
    {
      l--;
      open_word ++;

      /*
        If the current word length is near the line width it will be
        hard to fit it all on a line, so we should just leave as much
        of it as possible on this line. Remove the fraction if you
        only want longer words to break.
      */
      if (open_word + close_word > w * 0.8)
      {
        l = w;
        break;
      }
    }

    /*
      We now have a line width we wish to use. Just make a final check
      there are no newlines in the middle of the line. If there are,
      break at that point instead.
    */
    for (i = 0; i < l; i++)
    {
      if (s[p + i] == '\n')
      {
        l = i;
        break;
      }
    }

  make_new_line:
    /*
      We have determined the line beginning at offset p should be of length l.
      Add it to the strwrap buffer.
    */
    if (!strwrap_buf_add_line(&buf, &s[p], l))
        return 0;

    /*
      Move on to the next line. This needs to be 1 less than the
      desired width or we will drop characters in the middle of
      really long words.
    */
    if (l == w)
      l--;

    p += l + 1;
  }

#ifdef TRIM_ARRAYS
  /* Finally, relinquish excess memory (if any) we don't need */
  if (buf.n_allocated > buf.n_used)
  {
#ifdef DBG_LINE_WRAPPING
    printf ("Relinquishing excess memory: n_used=%zu, n_allocated=%zu\n", buf.n_used, buf.n_allocated);
#endif
    strwrap_buf_resize(&buf, buf.n_used, false);
  }
#endif // TRIM_ARRAYS

  *line_ret = buf.line;
  *len_ret = buf.len;

  return buf.n_used;
}

#if DBG_LINE_WRAPPING

/*
  Test program for strwrap.
*/
int main()
{
  char test[700];
  char shit[100];
  char ** line;
  int * len;
  int lines;
  int i;
  int w;

  /* Prepare the string we wish to wrap */
  strcpy(test, "Hey this is a test ok testing some more let's see where this line breaks just a couple words more andareallylongwordthatshouldbreaksomewhereinhalf to see it's really working    and    now    let's see    how     it     works with   lots  of   whitespace and a couple of\nnewlines and also\n\ndouble newlines in different arrangements \n\n andanotherreallylongwordrightafteranewlinesowecanseeit'sworkingallright and now let's see how it aligns with the full line width\naaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa and line width + 1\n aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab yeah it seems pretty ok now the last line should be 10 wide\nok thx bye");

  /* The width of the destination "box" */
  w = 33;

  /* Call strwrap like this to wrap the string */
  lines = strwrap(test, sizeof(test), w, &line, &len);

  /*
    Print the result. We'll print the length of each line we received
    and pad each line to w width.
  */
  printf("Got %d lines:\n\n", lines);

  for (i = 0; i < lines; i++)
  {
    strncpy(shit, line[i], len[i]);
    shit[len[i]] = '\0';
    printf("%4d |%-*s|\n", len[i], w, shit);
  }

  /* This is the only cleanup needed. */
  free(line);
  free(len);

  return 0;
}
#endif // DBG_LINE_WRAPPING
