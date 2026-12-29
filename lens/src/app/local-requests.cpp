/**
 * @file local-requests.cpp
 */

#include "local-requests.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace lens {

namespace {

/**
 * `write-file`: the text, byte for byte, to the path -- G2.9.
 *
 * Binary mode, so the file holds exactly the transcript's bytes on every
 * platform; a transcript written on Windows and diffed on Linux should not
 * differ in every line.
 */
void writeFile( Model& model, const CommandRequest& request )
{
    std::FILE* file = std::fopen( request.path.c_str(), "wb" );
    if( !file ) {
        model.setMessage( "cannot write " + request.path + ": "
                          + std::strerror( errno ) );
        return;
    }

    const std::size_t written =
        std::fwrite( request.text.data(), 1, request.text.size(), file );
    const bool failed = written != request.text.size();
    const int closeError = std::fclose( file );

    if( failed || closeError != 0 ) {
        model.setMessage( "writing " + request.path + " failed: "
                          + std::strerror( errno ) );
        return;
    }

    std::size_t lines = 0;
    for( std::size_t i = 0; i < request.text.size(); ++i ) {
        if( request.text[i] == '\n' ) { ++lines; }
    }
    std::ostringstream os;
    os << "wrote " << lines << ( lines == 1 ? " line" : " lines" )
       << " to " << request.path;
    model.setMessage( os.str() );
}

/** The answer's frame: who asked, about what, and their label. */
LocalAnswer answerTo( const CommandRequest& request )
{
    LocalAnswer answer;
    answer.kind = request.kind;
    answer.module = request.module;
    answer.path = request.path;
    answer.tag = request.text;
    return answer;
}

/** `file.read`: the whole file, bytes as they are. */
LocalAnswer readFile( const CommandRequest& request )
{
    LocalAnswer answer = answerTo( request );
    /* A directory opens and reads as nothing; a FIFO would stop lens until
     * somebody wrote to it. */
    std::error_code error;
    const std::filesystem::file_status status = std::filesystem::status( request.path, error );
    if( std::filesystem::is_directory( status ) || std::filesystem::is_fifo( status ) ) {
        answer.why = "cannot read " + request.path + ": it is not a file";
        return answer;
    }
    std::ifstream in( request.path.c_str(), std::ios::binary );
    if( !in ) {
        answer.why = "cannot read " + request.path;
        return answer;
    }
    std::ostringstream text;
    text << in.rdbuf();
    answer.text = text.str();
    answer.ok = true;
    return answer;
}

/**
 * `file.list`: the names in a directory, sorted -- so what a module shows
 * of one does not depend on the order a filesystem happens to keep.
 */
LocalAnswer listDirectory( const CommandRequest& request )
{
    namespace fs = std::filesystem;
    LocalAnswer answer = answerTo( request );
    std::error_code error;
    fs::directory_iterator it( fs::u8path( request.path ), error );
    if( error ) {
        answer.why = "cannot list " + request.path + ": " + error.message();
        return answer;
    }
    for( const fs::directory_entry& entry : it ) {
        answer.entries.push_back( entry.path().filename().u8string() );
    }
    std::sort( answer.entries.begin(), answer.entries.end() );
    answer.ok = true;
    return answer;
}

} // namespace


bool performLocalRequest( Model& model, const CommandRequest& request )
{
    if( request.kind == "write-file" ) {
        writeFile( model, request );
        return true;
    }
    if( request.kind == "file.read" ) {
        model.foldLocal( readFile( request ) );
        return true;
    }
    if( request.kind == "file.list" ) {
        model.foldLocal( listDirectory( request ) );
        return true;
    }
    return false;
}


void dispatchRequests( Model& model, const std::vector<CommandRequest>& requests,
                       const std::function<void( const CommandRequest& )>& issue )
{
    std::vector<CommandRequest> pending = requests;
    /* Bounded, as the script's settle loop is: an answer that always asks
     * again must not hang lens. */
    for( int round = 0; round < 64 && !pending.empty(); ++round ) {
        for( const CommandRequest& request : pending ) {
            if( !performLocalRequest( model, request ) ) {
                issue( request );
            }
        }
        pending = model.takeRequests();
    }
    /* Anything still asked for is the session's to settle. */
    for( const CommandRequest& request : pending ) {
        model.queueRequest( request );
    }
}

} // namespace lens
