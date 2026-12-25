// SPDX-License-Identifier: AGPL-3.0-or-later
// The reader of an HTTP server's answer (src/services/HttpAnswerReader.h), each read whole and cut anywhere to the same end:
// its status and headers, its body by its length, by its chunks and until the server closes, the answers without a body and
// those that say to go on; and what isn't HTTP, or is past a limit, given up.
#include "TestHelpers.h"
#include "services/HttpAnswerReader.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace
{
using phazite::HttpAnswerReader;
using namespace std::string_literals;

struct ReadAnswer
{
    int status = 0;
    std::string body {};
    bool isOver = false; // no more was worth reading

    bool operator== (const ReadAnswer&) const = default;
};

ReadAnswer readBySteps (HttpAnswerReader& reader, std::string_view bytes, std::size_t step)
{
    ReadAnswer read;

    while (! bytes.empty() && ! read.isOver)
    {
        read.isOver = ! reader.read (bytes.substr (0, step),
                                     [&read] (std::string_view body)
                                     {
                                         CHECK_FALSE (body.empty());
                                         read.body += body;
                                         return true;
                                     });
        bytes.remove_prefix (std::min (step, bytes.size()));
    }

    read.status = reader.getStatus();
    return read;
}

ReadAnswer readAnswer (const std::string& bytes)
{
    HttpAnswerReader atOnce;
    const auto whole = readBySteps (atOnce, bytes, bytes.size());

    for (const auto step : { 1u, 2u, 3u, 7u })
    {
        INFO ("cut each " << step);
        HttpAnswerReader cut;
        CHECK ((readBySteps (cut, bytes, step) == whole));
    }

    return whole;
}

const std::string ok = "HTTP/1.1 200 OK\r\n", chunked = ok + "Transfer-Encoding: chunked\r\n\r\n";
} // namespace

TEST_CASE ("An answer's body is read by its length, by its chunks, or until the server closes")
{
    CHECK ((readAnswer (ok + "Content-Length: 5\r\n\r\nhello, and more") == ReadAnswer { 200, "hello", true }));
    CHECK ((readAnswer (ok + "Content-Length: 0\r\n\r\n") == ReadAnswer { 200, "", true }));
    CHECK ((readAnswer (chunked + "5\r\nhello\r\n00B;name=value\r\n, and more\n\r\n0\r\nTrailer: 1\r\n\r\n")
            == ReadAnswer { 200, "hello, and more\n", true }));
    CHECK ((readAnswer ("HTTP/1.0 200\r\n\r\nall of it\r\n") == ReadAnswer { 200, "all of it\r\n", false }));

    // Not whole yet.
    CHECK ((readAnswer (ok + "Content-Length: 5\r\n\r\nhell") == ReadAnswer { 200, "hell", false }));
    CHECK ((readAnswer (chunked + "5\r\nhel") == ReadAnswer { 200, "hel", false }));
    CHECK ((readAnswer (ok + "Content-Length: 5\r\n") == ReadAnswer { 0, "", false }));

    // Chunks count before a length, and a line may end in a line feed alone.
    CHECK (
        (readAnswer ("HTTP/1.1 200 OK\nContent-Length: 1\ntransfer-encoding: Chunked\n\n2\nhi\n0\n\n") == ReadAnswer { 200, "hi", true }));
}

TEST_CASE ("An answer without a body is whole with its headers, and one that says to go on is followed by the answer itself")
{
    for (const auto* status : { "204 No Content", "304 Not Modified", "101 Switching Protocols" })
        CHECK (readAnswer ("HTTP/1.1 "s + status + "\r\nContent-Length: 5\r\n\r\n").isOver);

    HttpAnswerReader reader;
    const auto read = readBySteps (reader,
                                   "HTTP/1.1 100 Continue\r\nRetry-After: 1\r\n\r\nHTTP/1.1 429 Too Many Requests\r\n"
                                   "RETRY-AFTER:\t7 \r\nX-Odd: \xff\xfe\x01\r\n\r\nslow down",
                                   3);
    CHECK ((read == ReadAnswer { 429, "slow down", false }));
    CHECK (reader.getHeader ("Retry-After") == "7");
    CHECK (reader.getHeader ("x-odd") == "???");
    CHECK (reader.getHeader ("Location").isEmpty());
}

TEST_CASE ("What isn't HTTP, or is past a reader's limits, is given up, with no status where its headers never came whole")
{
    for (const auto& bytes : { "SSH-2.0-OpenSSH_9.6\r\n"s, "<html>\r\n"s, "\r\n"s, "HTTP/2 200 OK\r\n"s, "HTTP/1.1 2x0 OK\r\n"s,
                               "HTTP/1.1 99 Low\r\n"s, ok + "Content-Length: 5a\r\n\r\nhello", ok + "Content-Length: -5\r\n\r\nhello",
                               ok + "Content-Length: 9999999999999999\r\n\r\nhello", std::string (HttpAnswerReader::maxLineBytes + 1, 'a'),
                               ok + "X-Long: " + std::string (HttpAnswerReader::maxLineBytes, 'a') })
    {
        INFO (bytes.substr (0, 60));
        CHECK ((readAnswer (bytes) == ReadAnswer { 0, "", true }));
    }

    // Too many headers, counted over every head that says to go on.
    std::string endless = ok;

    for (int i = 0; i < HttpAnswerReader::maxHeadLines; ++i)
        endless += "X-More: a\r\n";

    CHECK ((readAnswer (endless + "\r\n") == ReadAnswer { 0, "", true }));
    endless = {};

    for (int i = 0; i < HttpAnswerReader::maxHeadLines; ++i)
        endless += "HTTP/1.1 100 Continue\r\n\r\n";

    CHECK (readAnswer (endless).isOver);

    // A chunk whose size is none, or that doesn't end where it says: what came before it stays.
    CHECK ((readAnswer (chunked + "hello\r\n") == ReadAnswer { 200, "", true }));
    CHECK ((readAnswer (chunked + "\r\n") == ReadAnswer { 200, "", true }));
    CHECK ((readAnswer (chunked + "2\r\nhello\r\n0\r\n\r\n") == ReadAnswer { 200, "he", true }));
}

TEST_CASE ("A body's taker ends the reading where it wants no more")
{
    HttpAnswerReader reader;
    int taken = 0;
    const HttpAnswerReader::TakeBody takeOne = [&taken] (std::string_view)
    {
        ++taken;
        return false;
    };
    CHECK (reader.read (ok + "\r\n", takeOne));
    CHECK_FALSE (reader.read ("one", takeOne));
    CHECK_FALSE (reader.read ("two", takeOne));
    CHECK (taken == 1);
    CHECK (reader.getStatus() == 200);
}
