/**
 * @file unicode.cpp
 *
 * See unicode.hpp. Moved out of cell-grid.cpp for G3.6 part 2, which needs
 * the same answers in the editor as on the screen.
 */

#include "unicode.hpp"

namespace lens {

namespace {

struct Range {
    char32_t first;
    char32_t last;
};

/**
 * What extends the character before it (see extendsCluster()), and so
 * takes no columns of its own.
 *
 * Not the whole of Unicode's Mn/Me/Cf categories: the blocks a Unify
 * program, a comment or a diagnostic is realistically going to contain,
 * each checked against the corpus in lens/test/width-test.cpp. Sorted, so a
 * reader can find a gap; searched linearly, because it is short.
 */
const Range kExtend[] = {
    { 0x0300, 0x036F },   /* combining diacritical marks */
    { 0x0483, 0x0489 },   /* Cyrillic combining */
    { 0x0591, 0x05BD },   /* Hebrew points */
    { 0x05BF, 0x05BF }, { 0x05C1, 0x05C2 }, { 0x05C4, 0x05C5 }, { 0x05C7, 0x05C7 },
    { 0x0610, 0x061A },   /* Arabic */
    { 0x064B, 0x065F },
    { 0x0670, 0x0670 },
    { 0x06D6, 0x06DC }, { 0x06DF, 0x06E4 }, { 0x06E7, 0x06E8 }, { 0x06EA, 0x06ED },
    { 0x0900, 0x0903 },   /* Devanagari signs */
    { 0x093A, 0x093C }, { 0x093E, 0x094F }, { 0x0951, 0x0957 }, { 0x0962, 0x0963 },
    { 0x0981, 0x0983 },   /* Bengali */
    { 0x09BC, 0x09BC }, { 0x09BE, 0x09C4 }, { 0x09C7, 0x09CD },
    { 0x0E31, 0x0E31 },   /* Thai vowel signs and tone marks */
    { 0x0E34, 0x0E3A }, { 0x0E47, 0x0E4E },
    { 0x0EB1, 0x0EB1 },   /* Lao */
    { 0x0EB4, 0x0EBC }, { 0x0EC8, 0x0ECD },
    { 0x1160, 0x11FF },   /* Hangul medial vowels and final consonants */
    { 0x1AB0, 0x1AFF },   /* combining diacritical marks extended */
    { 0x1DC0, 0x1DFF },   /* combining diacritical marks supplement */
    { 0x200B, 0x200F },   /* zero-width space, joiners, direction marks */
    { 0x202A, 0x202E }, { 0x2060, 0x2064 },
    { 0x20D0, 0x20F0 },   /* combining marks for symbols */
    { 0x302A, 0x302F },   /* CJK tone marks */
    { 0x3099, 0x309A },   /* kana voiced-sound marks, combining */
    { 0xD7B0, 0xD7FF },   /* Hangul jamo extended B: more vowels and finals */
    { 0xFE00, 0xFE0F },   /* variation selectors */
    { 0xFE20, 0xFE2F },   /* combining half marks */
    { 0xFEFF, 0xFEFF },   /* zero-width no-break space */
    { 0x1F3FB, 0x1F3FF }, /* emoji skin-tone modifiers */
    { 0xE0020, 0xE007F }, /* tag characters */
    { 0xE0100, 0xE01EF }, /* variation selectors supplement */
};

/** East Asian Wide and Fullwidth, and the emoji blocks: two columns. */
const Range kWide[] = {
    { 0x1100, 0x115F },   /* Hangul jamo initial consonants */
    { 0x231A, 0x231B }, { 0x23E9, 0x23EC }, { 0x23F0, 0x23F0 }, { 0x23F3, 0x23F3 },
    { 0x25FD, 0x25FE }, { 0x2614, 0x2615 }, { 0x2648, 0x2653 }, { 0x267F, 0x267F },
    { 0x2693, 0x2693 }, { 0x26A1, 0x26A1 }, { 0x26AA, 0x26AB }, { 0x26BD, 0x26BE },
    { 0x26C4, 0x26C5 }, { 0x26CE, 0x26CE }, { 0x26D4, 0x26D4 }, { 0x26EA, 0x26EA },
    { 0x26F2, 0x26F3 }, { 0x26F5, 0x26F5 }, { 0x26FA, 0x26FA }, { 0x26FD, 0x26FD },
    { 0x2705, 0x2705 }, { 0x270A, 0x270B }, { 0x2728, 0x2728 }, { 0x274C, 0x274C },
    { 0x274E, 0x274E }, { 0x2753, 0x2755 }, { 0x2757, 0x2757 }, { 0x2795, 0x2797 },
    { 0x27B0, 0x27B0 }, { 0x27BF, 0x27BF }, { 0x2B1B, 0x2B1C }, { 0x2B50, 0x2B50 },
    { 0x2B55, 0x2B55 },   /* emoji presentation in the BMP */
    { 0x2E80, 0x303E },   /* CJK radicals, Kangxi, CJK symbols */
    { 0x3041, 0x33FF },   /* hiragana .. CJK compatibility */
    { 0x3400, 0x4DBF },   /* CJK extension A */
    { 0x4E00, 0x9FFF },   /* CJK unified ideographs */
    { 0xA000, 0xA4CF },   /* Yi */
    { 0xA960, 0xA97F },   /* Hangul jamo extended A: more initials */
    { 0xAC00, 0xD7A3 },   /* Hangul syllables */
    { 0xF900, 0xFAFF },   /* CJK compatibility ideographs */
    { 0xFE10, 0xFE19 },   /* vertical forms */
    { 0xFE30, 0xFE6F },   /* CJK compatibility forms, small forms */
    { 0xFF00, 0xFF60 },   /* fullwidth forms -- but not FF61..FFDC, halfwidth */
    { 0xFFE0, 0xFFE6 },
    { 0x16FE0, 0x16FE4 }, { 0x17000, 0x18AFF }, /* Tangut */
    { 0x1B000, 0x1B2FF }, /* kana supplement and extensions */
    { 0x1F004, 0x1F004 }, { 0x1F0CF, 0x1F0CF }, { 0x1F18E, 0x1F18E },
    { 0x1F191, 0x1F19A }, { 0x1F200, 0x1F202 }, { 0x1F210, 0x1F23B },
    { 0x1F240, 0x1F248 }, { 0x1F250, 0x1F251 }, { 0x1F260, 0x1F265 },
    { 0x1F300, 0x1F64F }, /* pictographs, emoticons */
    { 0x1F680, 0x1F6FF }, /* transport and map */
    { 0x1F7E0, 0x1F7EB },
    { 0x1F90C, 0x1F9FF }, /* supplemental symbols and pictographs */
    { 0x1FA70, 0x1FAFF }, /* symbols and pictographs extended A */
    { 0x20000, 0x2FFFD }, /* CJK extensions B.. */
    { 0x30000, 0x3FFFD },
};

bool inRanges( char32_t ch, const Range* ranges, std::size_t count )
{
    for( std::size_t i = 0; i < count; ++i ) {
        if( ch >= ranges[i].first && ch <= ranges[i].last ) {
            return true;
        }
    }
    return false;
}

} // namespace

int displayWidth( char32_t ch )
{
    if( 0 == ch ) {
        return 0;
    }
    if( ch < 0x20 || ( ch >= 0x7F && ch < 0xA0 ) ) {
        /* Control characters are never drawn; the caller substitutes. */
        return 0;
    }
    if( extendsCluster( ch ) ) {
        return 0;
    }
    if( inRanges( ch, kWide, sizeof( kWide ) / sizeof( kWide[0] ) ) ) {
        return 2;
    }
    return 1;
}


int displayWidth( const std::string& utf8 )
{
    int total = 0;
    for( const Cluster& c : clusters( utf8 ) ) {
        total += c.width;
    }
    return total;
}


std::vector<char32_t> decodeUtf8( const std::string& utf8 )
{
    std::vector<char32_t> out;
    std::size_t i = 0;

    while( i < utf8.size() ) {
        const unsigned char lead = (unsigned char) utf8[i];
        int extra = 0;
        char32_t ch = 0;

        if( lead < 0x80 ) {
            ch = lead; extra = 0;
        } else if( ( lead & 0xE0 ) == 0xC0 ) {
            ch = lead & 0x1F; extra = 1;
        } else if( ( lead & 0xF0 ) == 0xE0 ) {
            ch = lead & 0x0F; extra = 2;
        } else if( ( lead & 0xF8 ) == 0xF0 ) {
            ch = lead & 0x07; extra = 3;
        } else {
            out.push_back( 0xFFFD );
            ++i;
            continue;
        }

        if( i + (std::size_t) extra >= utf8.size() ) {
            out.push_back( 0xFFFD );
            break;
        }

        bool ok = true;
        for( int k = 1; k <= extra; ++k ) {
            const unsigned char cont = (unsigned char) utf8[ i + (std::size_t) k ];
            if( ( cont & 0xC0 ) != 0x80 ) { ok = false; break; }
            ch = ( ch << 6 ) | ( cont & 0x3F );
        }

        if( !ok ) {
            out.push_back( 0xFFFD );
            ++i;
            continue;
        }

        out.push_back( ch );
        i += (std::size_t) extra + 1;
    }

    return out;
}


std::string encodeUtf8( char32_t ch )
{
    std::string out;
    if( ch < 0x80 ) {
        out += (char) ch;
    } else if( ch < 0x800 ) {
        out += (char) ( 0xC0 | ( ch >> 6 ) );
        out += (char) ( 0x80 | ( ch & 0x3F ) );
    } else if( ch < 0x10000 ) {
        out += (char) ( 0xE0 | ( ch >> 12 ) );
        out += (char) ( 0x80 | ( ( ch >> 6 ) & 0x3F ) );
        out += (char) ( 0x80 | ( ch & 0x3F ) );
    } else {
        out += (char) ( 0xF0 | ( ch >> 18 ) );
        out += (char) ( 0x80 | ( ( ch >> 12 ) & 0x3F ) );
        out += (char) ( 0x80 | ( ( ch >> 6 ) & 0x3F ) );
        out += (char) ( 0x80 | ( ch & 0x3F ) );
    }
    return out;
}

bool extendsCluster( char32_t ch )
{
    return inRanges( ch, kExtend, sizeof( kExtend ) / sizeof( kExtend[0] ) );
}


namespace {

bool continuation( unsigned char c ) { return ( c & 0xC0 ) == 0x80; }

/**
 * The codepoint whose encoding starts at `at`; U+FFFD for a bad one.
 * Decoded in place, with no allocation: this runs for every cell of every
 * frame.
 */
char32_t codepointAt( const std::string& utf8, std::size_t at, std::size_t* out_end )
{
    const unsigned char lead = (unsigned char) utf8[at];
    std::size_t end = at + 1;
    while( end < utf8.size() && continuation( (unsigned char) utf8[end] ) ) { ++end; }
    if( out_end ) { *out_end = end; }
    int extra = 0;
    char32_t ch = 0;
    if( lead < 0x80 )                { return lead; }
    else if( ( lead & 0xE0 ) == 0xC0 ) { ch = lead & 0x1F; extra = 1; }
    else if( ( lead & 0xF0 ) == 0xE0 ) { ch = lead & 0x0F; extra = 2; }
    else if( ( lead & 0xF8 ) == 0xF0 ) { ch = lead & 0x07; extra = 3; }
    else                               { return 0xFFFD; }
    if( end - at != (std::size_t) extra + 1 ) { return 0xFFFD; }
    for( std::size_t k = at + 1; k < end; ++k ) {
        ch = ( ch << 6 ) | ( (unsigned char) utf8[k] & 0x3F );
    }
    return ch;
}

std::size_t previousCodepoint( const std::string& utf8, std::size_t at )
{
    if( at == 0 ) { return 0; }
    --at;
    while( at > 0 && continuation( (unsigned char) utf8[at] ) ) { --at; }
    return at;
}

} // namespace


std::size_t nextCluster( const std::string& utf8, std::size_t at )
{
    if( at >= utf8.size() ) { return utf8.size(); }
    std::size_t end = at;
    const char32_t first = codepointAt( utf8, at, &end );
    if( first == U'\n' ) { return end; }        // a newline is a cluster of its own
    while( end < utf8.size() ) {
        std::size_t after = end;
        const char32_t next = codepointAt( utf8, end, &after );
        if( !extendsCluster( next ) ) { break; }   // a newline never extends
        end = after;
    }
    return end;
}


std::size_t previousCluster( const std::string& utf8, std::size_t at )
{
    if( at == 0 ) { return 0; }
    std::size_t start = previousCodepoint( utf8, at );
    while( start > 0 && extendsCluster( codepointAt( utf8, start, NULL ) ) ) {
        const std::size_t before = previousCodepoint( utf8, start );
        if( codepointAt( utf8, before, NULL ) == U'\n' ) { break; }  // a lone mark starts a line
        start = before;
    }
    return start;
}


bool isClusterBoundary( const std::string& utf8, std::size_t at )
{
    if( at == 0 || at >= utf8.size() ) { return at <= utf8.size(); }
    if( continuation( (unsigned char) utf8[at] ) ) { return false; }
    return nextCluster( utf8, previousCluster( utf8, at ) ) == at;
}


std::vector<Cluster> clusters( const std::string& utf8 )
{
    std::vector<Cluster> out;
    std::size_t at = 0;
    while( at < utf8.size() ) {
        const std::size_t end = nextCluster( utf8, at );
        Cluster c;
        c.begin = at;
        c.end = end;
        std::size_t next = at;
        const char32_t first = codepointAt( utf8, at, &next );
        if( extendsCluster( first ) ) {
            /* Marks with nothing to sit on: drawn on a space, one column,
             * rather than vanishing or landing on the cell before. */
            c.base = U' ';
            c.marks.push_back( first );
            c.width = 1;
        } else {
            c.base = first;
            c.width = displayWidth( first );
        }
        while( next < end ) {
            c.marks.push_back( codepointAt( utf8, next, &next ) );
        }
        out.push_back( c );
        at = end;
    }
    return out;
}

} // namespace lens
