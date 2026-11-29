#if !defined( _LENS_MODEL_UNICODE_HPP )
#define _LENS_MODEL_UNICODE_HPP

/**
 * @file unicode.hpp
 *
 * What lens knows about Unicode: UTF-8, how wide a character is on a
 * terminal, and where one user-perceived character ends.
 *
 * One module for the screen and the editor both (G3.6 part 2): a cursor
 * that steps differently from how the grid draws is a cursor that sits in
 * the wrong column.
 */

#include <cstddef>
#include <string>
#include <vector>

namespace lens {

/**
 * How many columns a character occupies.
 *
 * Zero for combining marks, two for East Asian wide characters, one
 * otherwise. Without this a single CJK character in a clause head misaligns
 * every column to its right, in every panel and in every golden -- UI.md
 * section 3.1 names it explicitly for that reason.
 *
 * Per CODEPOINT: what extends a cluster (extendsCluster()) is zero, and a
 * cluster is as wide as its base. Measure text with the string overload,
 * which goes by cluster; gate G3.6's corpus (lens/test/width-test.cpp) holds
 * both to what a terminal does.
 */
int displayWidth( char32_t ch );

/** Columns occupied by a UTF-8 string: the sum of its clusters' widths. */
int displayWidth( const std::string& utf8 );

/** Decode UTF-8 into codepoints. Invalid bytes become U+FFFD. */
std::vector<char32_t> decodeUtf8( const std::string& utf8 );

/** Encode one codepoint as UTF-8. */
std::string encodeUtf8( char32_t ch );

/**
 * Whether `ch` belongs to the character before it rather than starting one
 * of its own: a combining mark, a variation selector, an emoji skin-tone
 * modifier, a Hangul medial vowel or final consonant (which compose with
 * the initial before them), a zero-width joiner.
 *
 * This is the whole of lens's clustering rule, and it is deliberately
 * LOCAL: whether a boundary falls before a codepoint depends on that
 * codepoint alone (and on the line start). Unicode's full rule (UAX #29)
 * also joins across a ZWJ and pairs regional indicators, which makes
 * inserting one character able to move a boundary elsewhere; lens draws
 * an emoji ZWJ sequence as its parts, and a flag as two letters, rather
 * than take that on.
 */
bool extendsCluster( char32_t ch );

/**
 * Byte offset of the next cluster boundary after `at` in UTF-8 text -- the
 * end of the user-perceived character starting at `at`. A cluster never
 * spans a newline.
 */
std::size_t nextCluster( const std::string& utf8, std::size_t at );

/** Byte offset of the start of the cluster before `at`. */
std::size_t previousCluster( const std::string& utf8, std::size_t at );

/** Whether `at` falls between two clusters (0 and the end always do). */
bool isClusterBoundary( const std::string& utf8, std::size_t at );

/** One user-perceived character, as the grid draws it. */
struct Cluster {
    std::size_t begin = 0;      //!< byte range in the text
    std::size_t end = 0;
    char32_t base = U' ';
    std::u32string marks;       //!< drawn in the same cell as `base`
    int width = 0;              //!< columns: that of `base`
};

/** Split UTF-8 text into clusters, in order, covering it exactly. */
std::vector<Cluster> clusters( const std::string& utf8 );

} // namespace lens

#endif // _LENS_MODEL_UNICODE_HPP
