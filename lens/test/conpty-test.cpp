/**
 * @file conpty-test.cpp
 *
 * Gate G8.2 on Windows: lens on a real Windows console, read back.
 *
 * "Windows Terminal / PowerShell is the supported path: VT processing
 * enabled at startup, goldens identical to Linux at the same geometry."
 * The goldens come from --script, which never touches a console, so on its
 * own a golden proves nothing about what a Windows user SEES. This runs the
 * real unify-lens.exe on a pseudo console -- ConPTY, the API Windows
 * Terminal itself hosts every shell through -- at a golden's geometry, folds
 * what the console wrote through the same small emulator the POSIX case
 * uses (vt-screen.hpp), and requires the screen to be the golden, character
 * for character. Then it types C-x C-c and requires a clean exit.
 *
 * The POSIX twin of this is the G8.2 case in pty-interaction-test.cpp.
 *
 * usage: lens-conpty-test <unify-lens.exe> <golden-dir>
 */

#include "../../unify/test/session/test-harness.hpp"
#include "vt-screen.hpp"

#if !defined( NOMINMAX )
#  define NOMINMAX
#endif
#if !defined( WIN32_LEAN_AND_MEAN )
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace unify_test;

std::string g_lensBinary;
std::string g_goldenDir;

/** Set when a case found no pseudo console, so the run says SKIPPED to
 *  ctest (exit 77) instead of passing over nothing. */
bool g_noConPty = false;

std::string readFile( const std::string& path )
{
    std::ifstream in( path.c_str(), std::ios::binary );
    std::ostringstream text;
    text << in.rdbuf();
    std::string out;
    for( char c : text.str() ) {
        if( c != '\r' ) {
            out += c;
        }
    }
    return out;
}

std::wstring widen( const std::string& text )
{
    if( text.empty() ) {
        return std::wstring();
    }
    const int n = MultiByteToWideChar( CP_UTF8, 0, text.data(), (int) text.size(), NULL, 0 );
    std::wstring out( (std::size_t) n, L'\0' );
    MultiByteToWideChar( CP_UTF8, 0, text.data(), (int) text.size(), &out[0], n );
    return out;
}

std::string tail( const std::string& text, std::size_t limit = 800 )
{
    return text.size() <= limit ? text : "..." + text.substr( text.size() - limit );
}

/**
 * unify-lens.exe on a pseudo console of `columns` x `rows`.
 *
 * Everything the console writes is read on a thread of its own from the
 * start: ConPTY blocks the child's writes, and in time its own shutdown,
 * on an output pipe nobody drains.
 */
class LensOnConPty {
public:
    LensOnConPty( int columns, int rows, const std::vector<std::string>& arguments )
        : m_columns( columns ), m_rows( rows )
    {
        HANDLE inputRead = NULL;
        HANDLE outputWrite = NULL;
        if( !CreatePipe( &inputRead, &m_inputWrite, NULL, 0 )
            || !CreatePipe( &m_outputRead, &outputWrite, NULL, 0 ) ) {
            UT_FAIL( "CreatePipe failed: " << GetLastError() );
        }

        COORD size;
        size.X = (SHORT) columns;
        size.Y = (SHORT) rows;
        const HRESULT created = CreatePseudoConsole( size, inputRead, outputWrite, 0, &m_console );
        /* The pseudo console holds its own duplicates now. */
        CloseHandle( inputRead );
        CloseHandle( outputWrite );
        if( FAILED( created ) ) {
            m_console = NULL;
            g_noConPty = true;
            UT_SKIP( "no pseudo console here (CreatePseudoConsole: 0x"
                     << std::hex << (unsigned long) created << ")" );
        }

        m_reader = std::thread( [ this ]() {
            char buffer[ 65536 ];
            DWORD got = 0;
            while( ReadFile( m_outputRead, buffer, sizeof( buffer ), &got, NULL ) && got > 0 ) {
                std::lock_guard<std::mutex> lock( m_mutex );
                m_raw.append( buffer, (std::size_t) got );
            }
        } );

        SIZE_T listSize = 0;
        InitializeProcThreadAttributeList( NULL, 1, 0, &listSize );
        m_attributes.resize( listSize );
        LPPROC_THREAD_ATTRIBUTE_LIST list =
            reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>( m_attributes.data() );
        if( !InitializeProcThreadAttributeList( list, 1, 0, &listSize )
            || !UpdateProcThreadAttribute( list, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                           m_console, sizeof( m_console ), NULL, NULL ) ) {
            UT_FAIL( "cannot attach the pseudo console to a process: " << GetLastError() );
        }
        m_listReady = true;

        STARTUPINFOEXW startup;
        ZeroMemory( &startup, sizeof( startup ) );
        startup.StartupInfo.cb = sizeof( startup );
        startup.lpAttributeList = list;
        /*
         * This test's own standard handles are ctest's pipes. Left to
         * default, a console child can be handed THOSE instead of the
         * pseudo console's -- and would then refuse to start, correctly,
         * with the G8.3 line. Naming no handles makes it take the console's.
         */
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = NULL;
        startup.StartupInfo.hStdOutput = NULL;
        startup.StartupInfo.hStdError = NULL;

        std::wstring commandLine = L"\"" + widen( g_lensBinary ) + L"\"";
        for( const std::string& argument : arguments ) {
            commandLine += L" " + widen( argument );
        }

        PROCESS_INFORMATION process;
        ZeroMemory( &process, sizeof( process ) );
        if( !CreateProcessW( NULL, &commandLine[0], NULL, NULL, FALSE,
                             EXTENDED_STARTUPINFO_PRESENT, NULL, NULL,
                             &startup.StartupInfo, &process ) ) {
            UT_FAIL( "cannot start " << g_lensBinary << ": " << GetLastError() );
        }
        CloseHandle( process.hThread );
        m_process = process.hProcess;
    }

    ~LensOnConPty()
    {
        if( m_process ) {
            TerminateProcess( m_process, 1 );
            WaitForSingleObject( m_process, 5000 );
            CloseHandle( m_process );
        }
        /* Closing the console ends its output; the reader then returns. */
        if( m_console ) {
            ClosePseudoConsole( m_console );
        }
        if( m_reader.joinable() ) {
            m_reader.join();
        }
        if( m_outputRead ) { CloseHandle( m_outputRead ); }
        if( m_inputWrite ) { CloseHandle( m_inputWrite ); }
        if( m_listReady ) {
            DeleteProcThreadAttributeList(
                reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>( m_attributes.data() ) );
        }
    }

    LensOnConPty( const LensOnConPty& ) = delete;
    LensOnConPty& operator = ( const LensOnConPty& ) = delete;

    /** The screen as the console has drawn it so far. */
    std::string screen()
    {
        std::string raw;
        {
            std::lock_guard<std::mutex> lock( m_mutex );
            raw = m_raw;
        }
        lens_test::VtScreen vt( m_columns, m_rows );
        vt.feed( raw );
        return vt.text();
    }

    /** Poll `done` until it holds or `ms` pass. */
    bool waitUntil( const std::function<bool()>& done, int ms )
    {
        const auto deadline = std::chrono::steady_clock::now()
                            + std::chrono::milliseconds( ms );
        for( ;; ) {
            if( done() ) {
                return true;
            }
            if( std::chrono::steady_clock::now() >= deadline ) {
                return false;
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
        }
    }

    void send( const std::string& bytes )
    {
        DWORD written = 0;
        if( !WriteFile( m_inputWrite, bytes.data(), (DWORD) bytes.size(), &written, NULL )
            || written != bytes.size() ) {
            UT_FAIL( "short write to the pseudo console" );
        }
    }

    /** Wait for lens to exit; false on timeout. */
    bool waitExit( int ms, DWORD& out_code )
    {
        if( WaitForSingleObject( m_process, (DWORD) ms ) != WAIT_OBJECT_0 ) {
            return false;
        }
        GetExitCodeProcess( m_process, &out_code );
        CloseHandle( m_process );
        m_process = NULL;
        return true;
    }

private:
    int m_columns;
    int m_rows;
    HPCON  m_console = NULL;
    HANDLE m_inputWrite = NULL;
    HANDLE m_outputRead = NULL;
    HANDLE m_process = NULL;
    std::vector<unsigned char> m_attributes;
    bool m_listReady = false;

    std::thread m_reader;
    std::mutex  m_mutex;
    std::string m_raw;
};

} // namespace


int main( int argc, char** argv )
{
    if( argc != 3 ) {
        std::fprintf( stderr, "usage: %s <unify-lens.exe> <golden-dir>\n", argv[0] );
        return 2;
    }
    g_lensBinary = argv[1];
    g_goldenDir = argv[2];

    Registry registry;

    for( const char* geometry : { "80x24", "120x40" } ) {
        registry.add( std::string( "G8.2 the screen on a Windows console is the browse-" )
                          + geometry + " golden, and C-x C-c exits 0",
                      [ geometry ]() {
            const std::string name = geometry;
            const int columns = std::atoi( name.c_str() );
            const int rows = std::atoi( name.c_str() + name.find( 'x' ) + 1 );
            const std::string golden = readFile( g_goldenDir + "/browse-" + name + ".expected" );
            UT_CHECK_MSG( !golden.empty(), "no golden for " << name );

            LensOnConPty lens( columns, rows,
                               { "--no-session", "--no-welcome", "--no-history",
                                 "--layout", "browse" } );

            std::string shown;
            const bool same = lens.waitUntil( [ & ]() {
                shown = lens.screen();
                return shown == golden;
            }, 15000 );
            UT_CHECK_MSG( same,
                          "the console never showed the golden within 15s.\n"
                          "  expected (test/golden/browse-" << name << ".expected):\n"
                              << golden << "  shown:\n" << shown );

            /*
             * C-x C-c, as two bytes. On a console these are key events, and
             * the second is Ctrl-C -- which a console in processed-input mode
             * turns into a CTRL_C_EVENT that kills the process, exit code
             * 0xC000013A, instead of a key. makeTerminal() switches that
             * mode off; this is what proves it.
             */
            lens.send( "\x18\x03" );
            DWORD code = 0;
            UT_CHECK_MSG( lens.waitExit( 10000, code ),
                          "C-x C-c did not make lens exit within 10s; the screen:\n"
                              << lens.screen() );
            UT_CHECK_MSG( code == 0,
                          "lens exited with 0x" << std::hex << (unsigned long) code
                              << " after C-x C-c, not 0" );
        } );
    }

    const int failures = registry.run( "lens on a Windows pseudo console" );
    if( failures != 0 ) {
        return 1;
    }
    return g_noConPty ? 77 : 0;
}
