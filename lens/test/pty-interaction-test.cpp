/**
 * @file pty-interaction-test.cpp
 *
 * The fourth test category, and the one that finally covers src/term/.
 *
 * ftxui-terminal.cpp says of itself: "its INTERACTIVE behaviour -- that a
 * real terminal produces the keys this expects, that resize arrives, that
 * the alternate screen is restored on exit -- is not verified in the
 * environment this was written in, which has no tty."
 *
 * That exemption cost a user-visible bug: every keystroke appeared to take
 * effect one keystroke late. Nothing on the other side of the ITerminal seam
 * could see it. The model was right, the grid handed to draw() was right,
 * the goldens were right -- and the frame was never put on the screen,
 * because FTXUI skips a redraw when no event of its own was processed and
 * lens mutates the grid out of band.
 *
 * So this suite opens a real pseudo-terminal, runs the real unify-lens
 * binary on it, types at it, and reads what comes back. No fake, no seam, no
 * exemption. It is deliberately small -- three cases, seconds to run -- and
 * deliberately not the place to test behaviour: everything that CAN be
 * asserted on the model side still is, in interaction-test.cpp. What is left
 * here is exactly the question a fake terminal cannot answer:
 *
 *     when the user presses a key, does a frame reach the screen?
 *
 * POSIX only. Windows has ConPTY, which is a different enough API to be its
 * own file if it is ever worth writing; the bug class this catches is not
 * platform-specific, so catching it on one platform catches it.
 */

#include "../../unify/test/session/test-harness.hpp"
#include "vt-screen.hpp"

#include <cerrno>
#include <functional>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#if defined( __APPLE__ ) || defined( __FreeBSD__ )
#  include <util.h>
#endif

namespace {

using namespace unify_test;

/** The binary under test, from argv[1]. */
std::string g_lensBinary;

/** unify-run, from argv[2], and whether it was built with readline (argv[3]). */
std::string g_unifyRunBinary;
bool g_unifyRunHasReadline = false;

/** unify-lensd, for the G7 cases; empty skips them. */
std::string g_lensdBinary;

/**
 * Everything a terminal emulator sends that is not text.
 *
 * Stripped before matching, because what a frame LOOKS like is not the
 * subject here -- whether it arrived is. FTXUI splits a run of text at every
 * attribute change, so "Menu" in a bold panel title can reach us with an SGR
 * sequence sitting in the middle of it; searching the raw stream would make
 * this suite fail on a colour change.
 */
std::string stripEscapes( const std::string& raw )
{
    std::string out;
    std::size_t i = 0;

    while( i < raw.size() ) {
        if( (unsigned char) raw[i] != 0x1B ) {
            out += raw[i];
            ++i;
            continue;
        }

        ++i;   /* the ESC itself */
        if( i >= raw.size() ) {
            break;
        }

        if( raw[i] == '[' ) {
            /* CSI: parameters, then one final byte in 0x40..0x7E. */
            ++i;
            while( i < raw.size()
                   && ( (unsigned char) raw[i] < 0x40
                        || (unsigned char) raw[i] > 0x7E ) ) {
                ++i;
            }
            ++i;
        } else if( raw[i] == ']' ) {
            /* OSC: up to BEL or ST. */
            ++i;
            while( i < raw.size() && raw[i] != '\a' ) {
                if( (unsigned char) raw[i] == 0x1B
                    && i + 1 < raw.size() && raw[i + 1] == '\\' ) {
                    ++i;
                    break;
                }
                ++i;
            }
            ++i;
        } else {
            ++i;   /* ESC + one byte */
        }
    }

    return out;
}


/** The last few hundred characters of what was seen, for a failure message. */
std::string tail( const std::string& text, std::size_t limit = 600 )
{
    if( text.size() <= limit ) {
        return text;
    }
    return "..." + text.substr( text.size() - limit );
}


/**
 * unify-lens, running on a pseudo-terminal we hold the other end of.
 *
 * The child gets the slave as a controlling terminal, which is what makes
 * `isatty` true and lets makeTerminal() take the path a user takes. Anything
 * less -- a pipe, a fake -- and the file under test is not the file running.
 */
class LensOnPty {
public:
    /**
     * @param program, arguments
     *     What to run. Empty means unify-lens as the original three cases
     *     run it; the history cases run unify-run -i, because readline only
     *     engages on a terminal and the file it keeps is what G2.8 is about.
     * @param home
     *     $HOME for the child, or empty to inherit. A test must never touch
     *     the real ~/.unify_history.
     */
    LensOnPty( int columns, int rows,
               const std::string& program = std::string(),
               const std::vector<std::string>& arguments = {},
               const std::string& home = std::string() )
    {
        m_master = ::posix_openpt( O_RDWR | O_NOCTTY );
        if( m_master < 0 ) {
            UT_SKIP( "no pseudo-terminal available (posix_openpt: "
                     << std::strerror( errno ) << ")" );
        }
        if( 0 != ::grantpt( m_master ) || 0 != ::unlockpt( m_master ) ) {
            UT_SKIP( "cannot grant/unlock a pseudo-terminal" );
        }

        const char* slaveName = ::ptsname( m_master );
        if( !slaveName ) {
            UT_SKIP( "ptsname failed" );
        }
        const std::string slavePath = slaveName;

        /*
         * The size is set on the master BEFORE the fork, so the child's
         * first TIOCGWINSZ already answers 120x40 -- lens reads the terminal
         * size once at startup and would otherwise lay out for whatever the
         * pty defaults to.
         */
        struct winsize ws;
        std::memset( &ws, 0, sizeof( ws ) );
        ws.ws_col = (unsigned short) columns;
        ws.ws_row = (unsigned short) rows;
        ::ioctl( m_master, TIOCSWINSZ, &ws );

        m_child = ::fork();
        if( m_child < 0 ) {
            UT_FAIL( "fork failed: " << std::strerror( errno ) );
        }

        if( 0 == m_child ) {
            /* Child. Nothing here may return; _exit on every failure. */
            ::setsid();

            const int slave = ::open( slavePath.c_str(), O_RDWR );
            if( slave < 0 ) {
                ::_exit( 127 );
            }
#if defined( TIOCSCTTY )
            ::ioctl( slave, TIOCSCTTY, 0 );
#endif
            /*
             * And again on the slave, now it is open. Linux keeps the size
             * set on the master above; macOS does not, and lens -- which
             * reads it once at startup -- laid out at 80x24 in a 120x40
             * case, cutting off the very text the case waited for. Found by
             * the first macOS CI run (gate G8.1).
             */
            ::ioctl( slave, TIOCSWINSZ, &ws );
            ::dup2( slave, STDIN_FILENO );
            ::dup2( slave, STDOUT_FILENO );
            ::dup2( slave, STDERR_FILENO );
            if( slave > STDERR_FILENO ) {
                ::close( slave );
            }
            ::close( m_master );

            ::setenv( "TERM", "xterm-256color", 1 );
            ::unsetenv( "COLORTERM" );
            if( !home.empty() ) {
                ::setenv( "HOME", home.c_str(), 1 );
            }

            if( program.empty() ) {
                ::execl( g_lensBinary.c_str(), g_lensBinary.c_str(),
                         "--no-session", "--welcome", (char*) NULL );
            } else {
                std::vector<char*> argv;
                argv.push_back( const_cast<char*>( program.c_str() ) );
                for( const std::string& argument : arguments ) {
                    argv.push_back( const_cast<char*>( argument.c_str() ) );
                }
                argv.push_back( NULL );
                ::execv( program.c_str(), argv.data() );
            }
            ::_exit( 127 );
        }
    }

    ~LensOnPty()
    {
        if( m_child > 0 ) {
            ::kill( m_child, SIGKILL );
            int status = 0;
            ::waitpid( m_child, &status, 0 );
        }
        if( m_master >= 0 ) {
            ::close( m_master );
        }
    }

    void send( const std::string& bytes )
    {
        const ssize_t written = ::write( m_master, bytes.data(), bytes.size() );
        if( written != (ssize_t) bytes.size() ) {
            UT_FAIL( "short write to the pty" );
        }
    }

    /** Read whatever arrives for `ms`, appending to the transcript. */
    void drainFor( int ms )
    {
        waitUntil( nullptr, ms );
    }

    /**
     * Read until `needle` appears in the (escape-stripped) transcript, or
     * `ms` elapses. An empty needle just reads for the whole time.
     */
    bool waitFor( const std::string& needle, int ms )
    {
        return waitUntil( [ & ]() {
            return !needle.empty() && m_text.find( needle ) != std::string::npos;
        }, ms );
    }

    /**
     * Read until `answer` is drawn under the last `input` drawn: on one of
     * the rows that follow it -- a "yes" or a solution may come first --
     * before the next prompt or the tile's edge.
     *
     * lens redraws the whole frame, so whatever an earlier line answered is
     * on screen at once -- "-- 1 solution" after the second of two queries
     * that each have one was found before the second had run, and a test
     * that killed lens on seeing it killed it before the change was done.
     * What is under THIS input is the answer to this input.
     */
    bool waitForBelow( const std::string& input, const std::string& answer, int ms )
    {
        return waitUntil( [ & ]() {
            const std::string::size_type at = m_text.rfind( input );
            if( at == std::string::npos ) {
                return false;
            }
            const std::string edge = "\xe2\x94\x82";   /* a tile's left edge */
            std::string::size_type row = m_text.find( '\n', at );
            while( row != std::string::npos ) {
                ++row;
                while( row < m_text.size() && m_text[ row ] == '\r' ) {
                    ++row;
                }
                if( m_text.compare( row, edge.size(), edge ) != 0 ) {
                    return false;   /* the tile ended */
                }
                row += edge.size();
                if( m_text.compare( row, answer.size(), answer ) == 0 ) {
                    return true;
                }
                if( m_text.compare( row, 2, "?-" ) == 0 ) {
                    return false;   /* the next input: not answered yet */
                }
                row = m_text.find( '\n', row );
            }
            return false;
        }, ms );
    }

    /** Read until `done()`, or `ms` elapses. A null `done` reads the whole time. */
    bool waitUntil( const std::function<bool()>& done, int ms )
    {
        const int kSliceMs = 25;
        /*
         * By the clock, not by counting slices: a poll that returns at once
         * because output is waiting took no 25 ms, and counting it as if it
         * had made a test that types a lot fall seconds behind lens -- which
         * draws a whole frame per key -- and time out reading frames long
         * since drawn. Found by the G7 case, which types thirty lines.
         */
        const auto deadline = std::chrono::steady_clock::now()
                            + std::chrono::milliseconds( ms );

        for( ;; ) {
            if( done && done() ) {
                return true;
            }
            if( std::chrono::steady_clock::now() >= deadline ) {
                return done && done();
            }

            struct pollfd pfd;
            pfd.fd = m_master;
            pfd.events = POLLIN;
            pfd.revents = 0;

            const int ready = ::poll( &pfd, 1, kSliceMs );

            if( ready > 0 ) {
                char buffer[ 65536 ];
                const ssize_t got = ::read( m_master, buffer, sizeof( buffer ) );
                if( got > 0 ) {
                    m_raw.append( buffer, (std::size_t) got );
                    m_text = stripEscapes( m_raw );
                } else if( got == 0 || ( got < 0 && errno == EIO ) ) {
                    /* The child closed the slave: EOF, EIO on Linux. */
                    m_eof = true;
                    return done && done();
                }
            }
        }
    }

    /** Forget everything seen so far, so the next assertion is about new output. */
    void clear()
    {
        m_raw.clear();
        m_text.clear();
    }

    /** Wait for the child to exit; returns false on timeout. */
    bool waitExit( int ms, int& out_status )
    {
        const int kSliceMs = 25;
        for( int waited = 0; waited <= ms; waited += kSliceMs ) {
            /* Keep reading: a full pty buffer would block the child's exit. */
            drainFor( kSliceMs );

            /*
             * Once the child has closed its end, poll() reports the hang-up
             * at once instead of waiting -- so without this the "ms" budget
             * is spent in a few hundred empty spins, long before a child
             * that is still saving its history has exited. Found by the
             * G2.8 cases: unify-run closes the terminal, then writes
             * ~/.unify_history, then exits.
             */
            if( m_eof ) {
                ::usleep( kSliceMs * 1000 );
            }

            const pid_t done = ::waitpid( m_child, &out_status, WNOHANG );
            if( done == m_child ) {
                m_child = -1;
                return true;
            }
        }
        return false;
    }

    /** Kill the child as a crash would: SIGKILL, no chance to clean up. */
    bool killHard( int& out_status )
    {
        if( m_child <= 0 ) {
            return false;
        }
        ::kill( m_child, SIGKILL );
        const pid_t done = ::waitpid( m_child, &out_status, 0 );
        m_child = -1;
        return done > 0;
    }

    const std::string& text() const { return m_text; }
    const std::string& raw() const { return m_raw; }
    bool eof() const { return m_eof; }

private:
    int   m_master = -1;
    pid_t m_child = -1;
    std::string m_raw;
    std::string m_text;
    bool  m_eof = false;
};


/** F10 as a terminal sends it, and the C-x C-c chord that quits lens. */
const char* const kF10 = "\x1B[21~";
const char* const kQuit = "\x18\x03";

/** Something only the welcome screen's browse layout draws. */
const char* const kWelcomeMarker = "Catalogue";

/**
 * Something only the active menu bar draws: its own hint line. F10 lights
 * the bar without dropping anything down, so there is no box to look for;
 * the hint line is drawn in plain attributes, so no SGR sequence can land
 * in the middle of it.
 */
const char* const kMenuMarker = "Enter Open  Esc Close";

/** A fresh directory to stand in for $HOME; removed by the caller. */
/**
 * unify-lensd, started in `dir` on 127.0.0.1:`port` (0: any free one), its
 * first line read for the port it took. Killed with SIGKILL -- as a crash
 * would -- by kill() or at the end of the scope.
 */
class Daemon {
public:
    Daemon( const std::string& dir, int port )
    {
        int out[ 2 ];
        if( ::pipe( out ) != 0 ) {
            UT_FAIL( "pipe failed" );
        }
        m_pid = ::fork();
        if( m_pid < 0 ) {
            UT_FAIL( "fork failed" );
        }
        if( m_pid == 0 ) {
            ::dup2( out[ 1 ], STDOUT_FILENO );
            ::close( out[ 0 ] );
            ::close( out[ 1 ] );
            if( ::chdir( dir.c_str() ) != 0 ) {
                ::_exit( 126 );
            }
            const std::string listen = "--listen=127.0.0.1:" + std::to_string( port );
            ::execl( g_lensdBinary.c_str(), g_lensdBinary.c_str(), listen.c_str(),
                     (char*) nullptr );
            ::_exit( 127 );
        }
        ::close( out[ 1 ] );
        std::string line;
        char c = 0;
        while( ::read( out[ 0 ], &c, 1 ) == 1 && c != '\n' ) {
            line += c;
        }
        ::close( out[ 0 ] );
        const std::string::size_type colon = line.rfind( ':' );
        if( line.find( "listening on" ) == std::string::npos || colon == std::string::npos ) {
            UT_FAIL( "unify-lensd did not start: '" << line << "'" );
        }
        m_port = std::atoi( line.c_str() + colon + 1 );
    }
    ~Daemon() { kill(); }

    int port() const { return m_port; }

    void kill()
    {
        if( m_pid > 0 ) {
            ::kill( m_pid, SIGKILL );
            int status = 0;
            ::waitpid( m_pid, &status, 0 );
            m_pid = -1;
        }
    }

private:
    pid_t m_pid = -1;
    int   m_port = 0;
};

std::string makeTemporaryHome()
{
    char pattern[] = "/tmp/lens-history-XXXXXX";
    const char* made = ::mkdtemp( pattern );
    if( !made ) {
        UT_FAIL( "mkdtemp failed: " << std::strerror( errno ) );
    }
    return made;
}


void removeTemporaryHome( const std::string& home )
{
    const std::string file = home + "/.unify_history";
    ::unlink( file.c_str() );
    ::unlink( ( file + ".lens-tmp" ).c_str() );
    ::rmdir( home.c_str() );
}


std::string readFile( const std::string& path )
{
    std::string contents;
    std::FILE* file = std::fopen( path.c_str(), "rb" );
    if( !file ) {
        return contents;
    }
    char buffer[ 4096 ];
    std::size_t got = 0;
    while( ( got = std::fread( buffer, 1, sizeof( buffer ), file ) ) > 0 ) {
        contents.append( buffer, got );
    }
    std::fclose( file );
    return contents;
}


/** Run unify-lens headlessly with HOME set; returns the final screen. */
std::string runLensScript( const std::string& home, const std::string& keys )
{
    const std::string script = home + "/script.keys";
    {
        std::FILE* file = std::fopen( script.c_str(), "wb" );
        if( !file ) {
            UT_FAIL( "cannot write " << script );
        }
        std::fputs( keys.c_str(), file );
        std::fclose( file );
    }
    const std::string command =
        "HOME='" + home + "' '" + g_lensBinary + "' --geometry 80x24 "
        "--layout run --no-session --no-welcome "
        "--history '" + home + "/.unify_history' --script '" + script + "'";

    std::string screen;
    std::FILE* pipe = ::popen( command.c_str(), "r" );
    if( !pipe ) {
        UT_FAIL( "popen failed" );
    }
    char buffer[ 4096 ];
    std::size_t got = 0;
    while( ( got = std::fread( buffer, 1, sizeof( buffer ), pipe ) ) > 0 ) {
        screen.append( buffer, got );
    }
    const int status = ::pclose( pipe );
    ::unlink( script.c_str() );
    UT_CHECK_MSG( status == 0, "unify-lens --script exited " << status );
    return screen;
}


void requireReadline()
{
    if( g_unifyRunBinary.empty() ) {
        UT_SKIP( "no unify-run binary was given to this test" );
    }
    if( !g_unifyRunHasReadline ) {
        UT_SKIP( "unify-run was built without GNU readline, so `unify-run -i` "
                 "keeps no history file to share -- install the readline "
                 "headers (libreadline-dev) to run this case" );
    }
}

} // namespace


int main( int argc, char** argv )
{
    if( argc < 2 ) {
        std::fprintf( stderr,
                      "usage: %s <path-to-unify-lens>\n", argv[0] );
        return 2;
    }
    g_lensBinary = argv[1];
    if( argc >= 3 ) {
        g_unifyRunBinary = argv[2];
    }
    if( argc >= 4 ) {
        g_unifyRunHasReadline = std::string( argv[3] ) == "readline";
    }
    if( argc >= 5 ) {
        /* Absolute: the daemon is started in a directory of its own. */
        char* resolved = ::realpath( argv[4], nullptr );
        g_lensdBinary = resolved ? resolved : argv[4];
        std::free( resolved );
    }

    Registry registry;

    /*
     * The baseline. If this fails, the two below tell you nothing -- lens
     * did not start, or the pty is not usable in this environment.
     */
    registry.add( "lens draws a first frame on a real terminal", []() {
        LensOnPty lens( 120, 40 );

        UT_CHECK_MSG( lens.waitFor( kWelcomeMarker, 5000 ),
                      "no first frame within 5s; lens wrote:\n"
                          << tail( lens.text() ) );
    } );

    /*
     * THE ONE THIS FILE EXISTS FOR.
     *
     * One keystroke in, one frame out. With the FTXUI redraw bug, the F10
     * arrives, the model opens the menu, lens hands the new grid to draw()
     * -- and FTXUI returns early without rendering it, because from its
     * point of view nothing happened. The menu then appears only when the
     * NEXT key is pressed, which is exactly what "the UI reacts one
     * keystroke late" feels like from the other side of the screen.
     *
     * So: press once, and require the frame WITHOUT pressing again.
     */
    registry.add( "one keystroke produces its frame, with no second keystroke",
                  []() {
        LensOnPty lens( 120, 40 );

        UT_CHECK_MSG( lens.waitFor( kWelcomeMarker, 5000 ),
                      "no first frame within 5s; lens wrote:\n"
                          << tail( lens.text() ) );

        /* Let the first frame finish, then forget it. */
        lens.drainFor( 300 );
        lens.clear();

        lens.send( kF10 );

        UT_CHECK_MSG( lens.waitFor( kMenuMarker, 3000 ),
                      "F10 was pressed and the menu never reached the screen "
                      "within 3s.\n"
                      "  The model opened it -- interaction-test.cpp proves "
                      "that -- so the frame\n"
                      "  was computed and dropped: the terminal backend is "
                      "not presenting what\n"
                      "  draw() was given. Everything after this keystroke is "
                      "one keystroke stale.\n"
                      "  What arrived instead:\n"
                          << tail( lens.text() ) );
    } );

    /*
     * The chord still works through a real terminal, and lens leaves. This
     * is also what proves the pty is being read the way a user's terminal
     * would read it: C-x C-c is two bytes with no escape sequence around
     * them, and a backend that swallowed the first would hang here.
     */
    registry.add( "C-x C-c quits, and lens exits 0", []() {
        LensOnPty lens( 120, 40 );

        UT_CHECK_MSG( lens.waitFor( kWelcomeMarker, 5000 ),
                      "no first frame within 5s; lens wrote:\n"
                          << tail( lens.text() ) );

        lens.drainFor( 300 );
        lens.send( kQuit );

        int status = 0;
        UT_CHECK_MSG( lens.waitExit( 5000, status ),
                      "C-x C-c did not make lens exit within 5s" );
        UT_CHECK_MSG( WIFEXITED( status ) && WEXITSTATUS( status ) == 0,
                      "lens exited abnormally after C-x C-c (status "
                          << status << ")" );
    } );

    /*
     * The Borland keys as a terminal sends them. Alt-F3 is the hard one:
     * `ESC [ 1 ; 3 R` has the shape of a cursor position report, and FTXUI
     * ate it until cmake/patch-ftxui.cmake. Only a real terminal's bytes
     * through the real parser can show that it arrives.
     */
    registry.add( "borland: Alt-F3 closes a tile, Alt-7 names one, Alt-X leaves", []() {
        LensOnPty lens( 120, 40, g_lensBinary,
                        { "--no-session", "--no-welcome", "--no-config", "--no-history",
                          "--no-journal", "--profile", "borland" } );
        UT_CHECK_MSG( lens.waitFor( kWelcomeMarker, 5000 ),
                      "no first frame within 5s; lens wrote:\n" << tail( lens.text() ) );

        /* Close every tile but the last: that says so, on the status line. */
        lens.drainFor( 300 );
        lens.clear();
        for( int i = 0; i < 12; ++i ) {
            lens.send( "\x1B[1;3R" );
            lens.drainFor( 60 );
        }
        UT_CHECK_MSG( lens.waitFor( "the last tile cannot be closed", 3000 ),
                      "Alt-F3 did not arrive:\n" << tail( lens.text() ) );

        lens.clear();
        lens.send( "\x1B" "7" );
        UT_CHECK_MSG( lens.waitFor( "there is no tile 7", 3000 ),
                      "Alt-7 did not arrive:\n" << tail( lens.text() ) );

        lens.send( "\x1B" "x" );
        int status = 0;
        UT_CHECK_MSG( lens.waitExit( 5000, status ), "Alt-X did not make lens exit within 5s" );
        UT_CHECK( WIFEXITED( status ) && WEXITSTATUS( status ) == 0 );
    } );

    registry.add( "borland: C-q, C-k and C-s arrive -- a terminal may keep them for itself", []() {
        /* C-q and C-s are the terminal driver's "go on" and "stop"; left to
         * it, the second freezes the screen. */
        LensOnPty lens( 120, 40, g_lensBinary,
                        { "--no-welcome", "--no-config", "--no-history", "--no-journal",
                          "--profile", "borland" } );
        UT_CHECK_MSG( lens.waitFor( kWelcomeMarker, 5000 ),
                      "no first frame within 5s; lens wrote:\n" << tail( lens.text() ) );
        lens.drainFor( 300 );
        lens.clear();
        lens.send( "\x13" );
        lens.send( "\x0B\x02" );                /* C-k C-b, outside Source */
        UT_CHECK_MSG( lens.waitFor( "in the Source panel", 3000 ),
                      "C-k C-b did not arrive:\n" << tail( lens.text() ) );

        lens.clear();
        lens.send( "\x1B[1;2P" );                /* S-F1: every command */
        UT_CHECK_MSG( lens.waitFor( "S-F1 _", 3000 ), tail( lens.text() ) );
        lens.send( "source.new\r" );
        UT_CHECK_MSG( lens.waitFor( "not yet defined", 3000 ), tail( lens.text() ) );
        lens.clear();
        lens.send( "red\x11\x06" );             /* C-q C-f */
        UT_CHECK_MSG( lens.waitFor( "Find:", 3000 ),
                      "C-q C-f did not arrive:\n" << tail( lens.text() ) );
    } );

    // -- G8.2: what the terminal shows is the golden ------------------------
    //
    // The golden screens come from --script, which never touches a terminal,
    // so a golden alone says nothing about what a user SEES. These run the
    // real binary on a real pty at a golden's geometry, fold what it wrote
    // through a small terminal emulator (vt-screen.hpp), and require the
    // screen to be that golden, character for character. The same case runs
    // under ConPTY on Windows (conpty-test.cpp), which is what makes
    // "goldens identical to Linux at the same geometry" a statement about
    // the screen rather than about the model.

    for( const char* geometry : { "80x24", "120x40" } ) {
        registry.add( std::string( "G8.2 the screen on a real terminal is the browse-" )
                          + geometry + " golden",
                      [ geometry ]() {
            const std::string name = geometry;
            const int columns = std::atoi( name.c_str() );
            const int rows = std::atoi( name.c_str() + name.find( 'x' ) + 1 );
            const std::string golden =
                readFile( std::string( LENS_GOLDEN_DIR ) + "/browse-" + name + ".expected" );
            UT_CHECK_MSG( !golden.empty(), "no golden for " << name );

            const std::string home = makeTemporaryHome();
            {
                LensOnPty lens( columns, rows, g_lensBinary,
                                { "--no-session", "--no-welcome", "--no-history",
                                  "--layout", "browse" },
                                home );
                std::string shown;
                const bool same = lens.waitUntil( [ & ]() {
                    lens_test::VtScreen screen( columns, rows );
                    screen.feed( lens.raw() );
                    shown = screen.text();
                    return shown == golden;
                }, 5000 );
                UT_CHECK_MSG( same,
                              "the terminal never showed the golden within 5s.\n"
                              "  expected (test/golden/browse-" << name << ".expected):\n"
                                  << golden << "  shown:\n" << shown );

                lens.send( kQuit );
                int status = 0;
                UT_CHECK_MSG( lens.waitExit( 5000, status ),
                              "C-x C-c did not make lens exit within 5s" );
                UT_CHECK_MSG( WIFEXITED( status ) && WEXITSTATUS( status ) == 0,
                              "lens exited abnormally (status " << status << ")" );
            }
            removeTemporaryHome( home );
        } );
    }

    // -- G2.8: one history file, two front ends ------------------------------

    registry.add( "G2.8 a line typed into unify-run -i is recalled by lens", []() {
        requireReadline();
        const std::string home = makeTemporaryHome();
        {
            LensOnPty repl( 80, 24, g_unifyRunBinary, { "-i" }, home );
            UT_CHECK_MSG( repl.waitFor( "ufy> ", 10000 ),
                          "unify-run never prompted:\n" << tail( repl.text() ) );
            repl.send( "probe_from_repl( 7 );\r" );
            UT_CHECK_MSG( repl.waitFor( "ufy> ", 10000 ),
                          "no second prompt:\n" << tail( repl.text() ) );
            repl.send( ":quit\r" );
            int status = 0;
            UT_CHECK_MSG( repl.waitExit( 10000, status ),
                          "unify-run did not exit on :quit" );
        }

        const std::string written = readFile( home + "/.unify_history" );
        UT_CHECK_MSG( written.find( "probe_from_repl( 7 );\n" ) != std::string::npos,
                      "unify-run's history file holds: '" << written << "'" );

        /* Up twice: past `:quit`, which readline records like any line. */
        const std::string screen = runLensScript( home, "Up\nUp\n" );
        UT_CHECK_MSG( screen.find( "?- probe_from_repl( 7 );" ) != std::string::npos,
                      "lens did not recall it; final screen:\n" << screen );
        removeTemporaryHome( home );
    } );

    registry.add( "G2.8 a line typed into lens is recalled by unify-run -i", []() {
        requireReadline();
        const std::string home = makeTemporaryHome();

        ( void ) runLensScript( home, "type probe_from_lens( 3 );\nEnter\n" );
        UT_CHECK_EQ( readFile( home + "/.unify_history" ),
                     std::string( "probe_from_lens( 3 );\n" ) );

        LensOnPty repl( 80, 24, g_unifyRunBinary, { "-i" }, home );
        UT_CHECK_MSG( repl.waitFor( "ufy> ", 10000 ),
                      "unify-run never prompted:\n" << tail( repl.text() ) );
        repl.clear();
        repl.send( "\x1B[A" );   /* Up, as a terminal sends it */
        UT_CHECK_MSG( repl.waitFor( "probe_from_lens( 3 );", 10000 ),
                      "readline did not recall lens's line:\n" << tail( repl.text() ) );
        repl.send( "\x15:quit\r" );   /* C-u clears the recalled line first */
        int status = 0;
        UT_CHECK( repl.waitExit( 10000, status ) );
        removeTemporaryHome( home );
    } );

    // -- G4.13: killed, restarted, recovered ---------------------------------

    registry.add( "G4.13 lens SIGKILLed mid-session comes back with the world it showed", []() {
        const std::string home = makeTemporaryHome();
        const std::string image = home + "/w.ufyimg";
        const std::string journal = home + "/w.ufyjournal";
        const std::vector<std::string> args = { "--no-welcome", "--layout", "run", image };
        /* Removed however the case ends: a failed check throws. */
        struct Cleanup {
            std::string home, image, journal;
            ~Cleanup()
            {
                ::unlink( image.c_str() );
                ::unlink( journal.c_str() );
                removeTemporaryHome( home );
            }
        } cleanup{ home, image, journal };

        {
            LensOnPty lens( 120, 40, g_lensBinary, args, home );
            UT_CHECK_MSG( lens.waitFor( "it cannot be opened", 10000 ),
                          "lens did not start on the new image:\n" << tail( lens.text() ) );

            /* Each line, and what the screen says it did, before the next. */
            const std::pair<const char*, const char*> steps[] = {
                { "colour( red );", "-- defined colour/1" },
                { "assert( colour( blue ) )", "-- 1 solution" },
                { "colour( green );", "-- defined colour/1" },
                { "retract( colour( red ) )", "-- 1 solution" },
            };
            for( const auto& step : steps ) {
                lens.drainFor( 100 );
                lens.clear();
                lens.send( std::string( step.first ) + "\r" );
                UT_CHECK_MSG( lens.waitForBelow( std::string( "?- " ) + step.first, step.second,
                                                 10000 ),
                              step.first << " never showed " << step.second << ":\n"
                                         << tail( lens.text() ) );
            }

            /* Seen on screen; now the crash, with nothing saved. */
            int status = 0;
            UT_CHECK( lens.killHard( status ) );
            UT_CHECK_MSG( WIFSIGNALED( status ) && WTERMSIG( status ) == SIGKILL, status );
        }
        UT_CHECK_MSG( !readFile( journal ).empty(), "no journal at " << journal );
        UT_CHECK_MSG( readFile( image ).empty(), "nothing was saved, yet " << image << " exists" );

        {
            LensOnPty lens( 120, 40, g_lensBinary, args, home );
            UT_CHECK_MSG( lens.waitFor( "Recover the session that ended without saving?", 10000 ),
                          "lens did not offer the journal:\n" << tail( lens.text() ) );
            lens.drainFor( 100 );
            lens.clear();
            lens.send( "y" );
            UT_CHECK_MSG( lens.waitFor( "-- recovered", 10000 ),
                          "not recovered:\n" << tail( lens.text() ) );

            lens.drainFor( 100 );
            lens.clear();
            lens.send( "colour( $c )\r" );
            UT_CHECK_MSG( lens.waitFor( "-- 2 solutions", 10000 ),
                          "the recovered world answered otherwise:\n" << tail( lens.text() ) );
            /* Which two: a terminal is sent only the cells that changed, so
             * each fact is asked on its own and its count read. */
            const std::pair<const char*, const char*> asks[] = {
                { "colour( blue )", "-- 1 solution" },
                { "colour( green )", "-- 1 solution" },
                { "colour( red )", "-- no solutions" },
            };
            for( const auto& ask : asks ) {
                lens.drainFor( 100 );
                lens.clear();
                lens.send( std::string( ask.first ) + "\r" );
                UT_CHECK_MSG( lens.waitForBelow( std::string( "?- " ) + ask.first, ask.second,
                                                 10000 ),
                              ask.first << " did not answer " << ask.second << ":\n"
                                        << tail( lens.text() ) );
            }

            /* Saved, as F2 offers: to the image lens was started with. */
            lens.clear();
            lens.send( "\x1BOQ" );
            UT_CHECK_MSG( lens.waitFor( "Save image to:", 5000 ), tail( lens.text() ) );
            lens.send( "\r" );
            UT_CHECK_MSG( lens.waitFor( "-- saved", 10000 ), tail( lens.text() ) );
            lens.send( kQuit );
            int status = 0;
            UT_CHECK( lens.waitExit( 10000, status ) );
        }
        UT_CHECK( !readFile( image ).empty() );
        UT_CHECK_MSG( readFile( journal ).empty(), "the journal outlived the save" );

    } );

    registry.add( "G7.3/G7.4 the daemon killed mid-query, then restarted: lens says so, and goes on", []() {
        if( g_lensdBinary.empty() ) {
            UT_SKIP( "no unify-lensd given" );
        }
        const std::string home = makeTemporaryHome();
        struct Cleanup {
            std::string home;
            ~Cleanup() { removeTemporaryHome( home ); }
        } cleanup{ home };

        std::unique_ptr<Daemon> daemon( new Daemon( home, 0 ) );
        const int port = daemon->port();
        const std::vector<std::string> args = {
            "--no-welcome", "--no-journal", "--layout", "run",
            "--connect", "127.0.0.1:" + std::to_string( port ) };
        LensOnPty lens( 120, 40, g_lensBinary, args, home );
        UT_CHECK_MSG( lens.waitFor( "remote:127.0.0.1", 10000 ),
                      "lens did not connect:\n" << tail( lens.text() ) );

        /* Mid-query: thirty answers, twenty shown, the rest waiting. */
        for( int i = 0; i < 30; ++i ) {
            lens.drainFor( 20 );
            lens.clear();
            const std::string line = "d( " + std::to_string( i ) + " );";
            lens.send( line + "\r" );
            UT_CHECK_MSG( lens.waitForBelow( "?- " + line, "-- defined d/1", 10000 ),
                          tail( lens.text() ) );
        }
        lens.drainFor( 100 );
        lens.clear();
        lens.send( "d( $x )\r" );
        UT_CHECK_MSG( lens.waitFor( "20 so far", 10000 ), tail( lens.text() ) );

        /* G7.3: the daemon dies. */
        daemon->kill();
        UT_CHECK_MSG( lens.waitFor( "lost the engine", 10000 ),
                      "lens did not say the engine was lost:\n" << tail( lens.text() ) );
        /* Still interactive: a line is typed, and the status line -- once
         * the message has been read -- says the session is degraded. */
        lens.drainFor( 100 );
        lens.clear();
        lens.send( "colour( red );" );
        UT_CHECK_MSG( lens.waitFor( "degraded", 5000 ) && lens.waitFor( "colour( red );", 5000 ),
                      tail( lens.text() ) );
        lens.send( "\r" );   /* waits for an engine */
        lens.drainFor( 300 );
        UT_CHECK( !lens.eof() );

        /* G7.4: a new daemon on the same port is another session. */
        daemon.reset( new Daemon( home, port ) );
        UT_CHECK_MSG( lens.waitFor( "is back, but a new one", 10000 ),
                      "lens did not see the new engine:\n" << tail( lens.text() ) );
        UT_CHECK_MSG( lens.waitFor( "-- aborted (lost with the engine)", 5000 ),
                      tail( lens.text() ) );
        /* The line typed while it was away went to the new one. */
        UT_CHECK_MSG( lens.waitFor( "-- defined colour/1", 10000 ), tail( lens.text() ) );
        lens.drainFor( 100 );
        lens.clear();
        lens.send( "d( $x )\r" );
        UT_CHECK_MSG( lens.waitForBelow( "?- d( $x )", "-- no solutions", 10000 ),
                      "the new engine answered as the old:\n" << tail( lens.text() ) );

        lens.send( kQuit );
        int status = 0;
        UT_CHECK( lens.waitExit( 10000, status ) );
        UT_CHECK_MSG( WIFEXITED( status ) && WEXITSTATUS( status ) == 0, status );
    } );

    return registry.run( "lens on a real pseudo-terminal" ) == 0 ? 0 : 1;
}
