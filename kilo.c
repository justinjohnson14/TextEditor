/*** includes ***/
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <string.h>
#include <sys/types.h>

/*** defines ***/
#define CTRL_KEY(k) ((k) & 0x1f)
#define KILO_VERSION "0.0.1"
#define _DEFAULT_SOURCE
#define _BSD_SOURCE
#define _GNU_SOURCE

enum editorKey
{
	ARROW_LEFT = 1000,
	ARROW_RIGHT,
	ARROW_UP,
	ARROW_DOWN,
	HOME_KEY,
	END_KEY,
	PAGE_UP,
	PAGE_DOWN
};

/*** data ***/
typedef struct erow
{
	int size;
	char *chars;
}erow;

struct editorConfig
{
	int cx, cy;
	int screenrows;
	int screencols;
	int numrows;
	erow row;
	int showWelcome; 
	struct termios orig_termios;
};

struct editorConfig E;

/*** terminal ***/
void die(const char *s)
{
	write(STDOUT_FILENO, "\x1b[2J",4);
	write(STDOUT_FILENO, "\x1b[H", 3);

	perror(s);
	exit(1);
}

void disableRawMode()
{
	if(tcsetattr(STDIN_FILENO, TCSAFLUSH, &E.orig_termios) == -1)
		die("tcsetattr");
}

void enableRawMode()
{
	if(tcgetattr(STDIN_FILENO, &E.orig_termios)==-1) die("tcgetattr");
	atexit(disableRawMode);

	struct termios raw = E.orig_termios;

	/* Disabling the following flags:
	 * ECHO - disable the terminal from printing each char typed back out.
	 * ICANON - disabling cononical mode so we are reading byte by byte instead of line by line.
	 * ISIG - disables sending the ctrl-C and ctrl-Z signals to the process.
	 * IXTEN - disables sending character literals with ctrl-V.
	 * IXON - disables ctrl-S and ctrl-Q functionality.
	 * ICRNL - removes ctrl-M newline functionality.
	 * OPOST - Turns off all ouput processing (does not add a carrige return or \r to output).
	 * BRKINT - Disables break condition from causing a SIGINT to be sent to program like pressing ctrl-C 
	 * INPCK - Enables parity checking which doesnt seem to apply to modern terminal emulators.
	 * ISTRIP - Causes 8th bit of each input byte to be stripped, meaning it will set it to 0.
	 * CS8 - Sets character size to 8 bits per byte.
	 */
	raw.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
	raw.c_oflag &= ~(OPOST);
	raw.c_cflag |= (CS8);
	raw.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
	raw.c_cc[VMIN] = 0;
	raw.c_cc[VTIME] = 1;

	if(tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) die("tcsetattr");
}

//Read key combo pressed and decide what type of action to pass back to caller
//This seems to determine the keymap other function seems to determine logic.
int editorReadKey()
{
	int nread;
	char c;
	while((nread = read(STDIN_FILENO, &c, 1)) != 1)
	{
		if(nread == -1 && errno != EAGAIN) die ("read");
	}

	if(c == '\x1b')
	{
		char seq[3];

		if(read(STDIN_FILENO, &seq[0], 1) != 1)return '\x1b';
		if(read(STDIN_FILENO, &seq[1], 1) != 1)return '\x1b';

		if(seq[0] == '[')
		{
			if(seq[1] >= '0' && seq[1] <= '9')
			{
				if(read(STDIN_FILENO, &seq[2], 1) != 1) return '\x1b';
				if(seq[2] == '~')
				{

					switch(seq[1])
					{
						case '1': return HOME_KEY;
						case '4': return END_KEY;
						case '5': return PAGE_UP;
						case '6': return PAGE_DOWN;
						case '7': return HOME_KEY;
						case '8': return END_KEY;
					}
				}
			}else
			{

				switch(seq[1])
				{
					case 'A': return ARROW_UP;
					case 'B': return ARROW_DOWN;
					case 'C': return ARROW_RIGHT;
					case 'D': return ARROW_LEFT;
					case 'H': return HOME_KEY;
					case 'F': return END_KEY;
				}
			}
		}else if (seq[0] == 'O')
		{
			switch(seq[1])
			{
				case 'H': return HOME_KEY;
				case 'F': return END_KEY;
			}
		}

		return '\x1b';
	} else
	{
		return c;
	}
}

// Calculates cursor position and saves it in arguments.
int getCursorPosition(int *rows, int *cols)
{
	char buf[32];
	unsigned int i=0;
	
	//n command (device status report) argument 6(cursor position) queries the current cursor position
	if(write(STDOUT_FILENO, "\x1b[6n", 4) != 4) return -1;
	
	//Read the response of last command from stdin, the response will be an escape sequence
	while(i<sizeof(buf)-1)
	{
		if(read(STDIN_FILENO, &buf[i],1) != 1) break;
		if(buf[i] == 'R') break;
		i++;
	}
	buf[i] = '\0';
	
	//Checking for correct format of output
	if(buf[0] != '\x1b' || buf[1] != '[') return -1;
	if(sscanf(&buf[2], "%d;%d", rows, cols) != 2) return -1;

	return 0;

	printf("\r\n&buf[1]: '%s'\r\n", &buf[1]);
}

int getWindowSize(int *rows, int *cols)
{
	struct winsize ws;

	if(ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1 || ws.ws_col == 0)
	{
		if(write(STDOUT_FILENO, "\x1b[999C\x1b[999B", 12) != 12) return -1;
		return getCursorPosition(rows, cols);
	} else
	{
		*cols = ws.ws_col;
		*rows = ws.ws_row;
		return 0;
	}
}

/*** file i/o ***/
void editorOpen(char *filename)
{
	FILE *fp = fopen(filename, "r");
	if(!fp) die("fopen");

	char *line = NULL;
	size_t linecap = 0;
	ssize_t linelen;
	linelen = getline(&line, &linecap, fp);
	if(linelen != -1)
	{
		while(linelen > 0 && (line[linelen-1] == '\n' || line[linelen-1] == '\r'))
			linelen--;

		E.row.size = linelen;
		E.row.chars = malloc(linelen + 1);
		memcpy(E.row.chars, line, linelen);
		E.row.chars[linelen] = '\0';
		E.numrows = 1;
	}
	free(line);
	fclose(fp);
}

/*** append buffer ***/
struct abuf
{
	char *b;
	int len;
};

#define ABUF_INIT {NULL, 0}

void abAppend(struct abuf *ab, const char *s, int len)
{
	char *new = realloc(ab->b, ab->len + len);

	if(new == NULL) return;
	memcpy(&new[ab->len], s, len);
	ab->b = new;
	ab->len += len;
}

void abFree(struct abuf *ab)
{
	free(ab->b);
}

/*** output ***/

/* editorDrawRows():
 * This function handles changes to the output buffer strictly related to the specific program function.
 * I beleive you enter this function assuming that the buffer is a blank slate and dont need to worry about any overhead meta data.
 */
void editorDrawRows(struct abuf *ab)
{
	int y;
	for (y = 0; y < E.screenrows; y++)
	{
		if( y>= E.numrows)
		{
			if (y == E.screenrows / 3)
			{
				char welcome[80];
				int welcomelen = snprintf(welcome, sizeof(welcome), "Kilo editor -- version %s", KILO_VERSION);
				if (welcomelen > E.screencols) welcomelen = E.screencols;
				int padding = (E.screencols - welcomelen) / 2;
				if(padding)
				{
					abAppend(ab, "~", 1);
					padding--;
				}
				while (padding--) abAppend(ab, " ", 1);
				abAppend(ab, welcome, welcomelen);
			} else
			{
				abAppend(ab, "~", 1);
			}
		} else
		{
			int len = E.row.size;
			if(len > E.screencols) len = E.screencols;
			abAppend(ab, E.row.chars, len);
		}
		
		abAppend(ab, "\x1b[K", 3);
		if(y < E.screenrows - 1)
			abAppend(ab, "\r\n",2);
	}
}

/* editorRefreshScreen():
 *  handles adding structure and metadata to output buffer before editorDrawRows is called.
 *  This function handles the preping the output buffer for a clean terminal and editorDrawRows
 *  handles proper formating for the application specific needs.
 *  To make the template i think i would keep this function with minimal changes but alter editorDrawRows significantly or make it blank 
 *  for the purpose of a template.
 */
void editorRefreshScreen()
{
	/* Instead of writing something to the screen everytime with write call,
	 * We append to a buffer then call write at the end of this function to write all screen changes at once.
	 * \x1b[ - When writing escape sequence to the terminal it will always start with '\x1b' followed by a '[' (2 bytes).
	 * ?25l - Hides the cursor.
	 * 2J - Clears entire screen.
	 * H - Cursor position command, used to position the cursor at 1,1.
	 */
	
	struct abuf ab = ABUF_INIT;

	abAppend(&ab, "\x1b[?25l", 6);
	abAppend(&ab, "\x1b[H", 3);

	
	editorDrawRows(&ab);

	char buf[32];
	
	//Setting cursor position to current stored cursor position
	snprintf(buf, sizeof(buf), "\x1b[%d;%dH", E.cy + 1, E.cx+1);
	abAppend(&ab, buf, strlen(buf));

	abAppend(&ab, "\x1b[?25h", 6);

	write(STDOUT_FILENO, ab.b, ab.len);
	abFree(&ab);
}

/*** input ***/
void editorMoveCursor(int key)
{
	switch(key)
	{
		case ARROW_LEFT:
			E.cx = (E.cx != 0) ? E.cx - 1 : 0;
			break;
		case ARROW_RIGHT:
			E.cx = (E.cx != E.screencols - 1) ? E.cx + 1 : E.screencols - 1;
			break;
		case ARROW_UP:
			E.cy = (E.cy != 0) ? E.cy - 1 : 0;
			break;
		case ARROW_DOWN:
			E.cy = (E.cy != E.screencols - 1) ? E.cy + 1 : E.screencols - 1;
			break;
	}
}

//Defines behaviour of pressed key based on context
void editorProcessKeypress()
{
	int c = editorReadKey();
	E.showWelcome = 0;

	switch(c)
	{
		case CTRL_KEY('q'):
			write(STDOUT_FILENO, "\x1b[2J",4);
			write(STDOUT_FILENO, "\x1b[H", 3);
			exit(0);
			break;
		//figre out how to go to end of text
		case HOME_KEY:
			E.cx = 0;
			break;
		case END_KEY:
			E.cx = E.screencols - 1;
			break;
		case PAGE_UP:
		case PAGE_DOWN:
			{
				int times = E.screenrows;
				while(times--)
					editorMoveCursor(c == PAGE_UP ? ARROW_UP : ARROW_DOWN);
			}
			break;
		case ARROW_UP:
		case ARROW_DOWN:
		case ARROW_LEFT:
		case ARROW_RIGHT:
			editorMoveCursor(c);
			break;
	}
}

/*** init ***/
void initEditor()
{
	E.cx = 0;
	E.cy = 0;
	E.numrows = 0;

	if(getWindowSize(&E.screenrows, &E.screencols)==-1)die("getWindowSize");
	E.showWelcome = 1;
}

int main(int argc, char** argv)
{
	enableRawMode();
	initEditor();
	if(argc >= 2)
		editorOpen(argv[1]);

	while (1)
	{
		editorRefreshScreen();
		editorProcessKeypress();
	}
	return 0;
}
