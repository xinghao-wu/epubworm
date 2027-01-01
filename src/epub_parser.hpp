#pragma once

#include "css.hpp"
#include "tinyxml2/tinyxml2.hpp"
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using TocData = std::vector<std::pair<std::string, std::filesystem::path>>;

// Note: all functions that traverse epub xml throw `std::runtime_error`
// (message beginning with `"malformed epub: "`) when an element, attribute, or
// element text they depend on is missing, instead of dereferencing a null
// pointer. Pointers they return are never null.

// Returns .opf file's path relative to `epubRootAbs`.
// Throws `std::runtime_error` if epub's `container.xml` failed to be loaded,
// or if it lacks `<container>/<rootfiles>/<rootfile full-path>`.
[[nodiscard]] auto getOPFRel(const std::filesystem::path& epubRootAbs)
    -> std::filesystem::path;

// Throws `std::runtime_error` if `<package>/<metadata>` is missing.
[[nodiscard]] auto getMetadata(const tinyxml2::XMLDocument& opf)
    -> const tinyxml2::XMLElement*;

// Throws `std::runtime_error` if `<dc:title>` or its text is missing.
[[nodiscard]] auto getTitle(const tinyxml2::XMLElement* metadata)
    -> std::string;

// Returns the text of every `<dc:creator>` element, joined by `" & "` when
// there are multiple (e.g. `"author1 & author2 & author3"`). Empty creator
// elements are skipped. Returns an empty string if no creators are found.
[[nodiscard]] auto getAuthor(const tinyxml2::XMLElement* metadata)
    -> std::string;

// Searches `manifest` for child element with attribute of value `id`,
// returning relative file path found in that element's `href` attribute.
// Unless an exception is thrown, the caller can safely assume the return
// value points to a valid, null-terminated string containing a file path.
// Throws `std::runtime_error` if no element matching `id` is found, or if an
// `<item>` searched lacks an `id` attribute, or the match lacks `href`.
[[nodiscard]] auto getHrefFromID(const tinyxml2::XMLElement* manifest,
                                 std::string_view id) -> const char*;

// Returns relative paths of the epub's xml files listed in `<spine>`,
// paths are relative to opf file's parent directory.
// In returned vector, the table of contents is the first element,
// the rest follow in order of appearance.
// Skips any elements with the attribute `linear="no"` (`nav.xhtml` usually).
// Throws `std::runtime_error` if `<package>`, `<spine>`, `<manifest>`,
// `<spine>`'s `toc` attribute, or an `<itemref>`'s `idref` attribute is
// missing, or if the spine has no linear `<itemref>` elements.
[[nodiscard]] auto getSpine(const tinyxml2::XMLDocument& opf)
    -> std::vector<std::filesystem::path>;

// Recursive helper function for `getTOC()`.
// Throws `std::runtime_error` if a `<navPoint>` lacks `<navLabel>/<text>`,
// that text, or `<content src>`.
auto collectNavPoints(const tinyxml2::XMLElement* parent, TocData& tocData,
                      const std::string& prefix = "") -> void;

// Returns a vector of pairs containing info about the TOC's navigation points.
// Only works on `toc.ncx` files (EPUB 2, but found in most EPUB 3 epubs),
// not `nav.xhtml` files (EPUB 3).
// Order of nav point pairs in vector is the same as their order in the TOC.
// First element of pair is the nav point's name,
// second element is its file's path relative to `toc.ncx`'s parent directory.
// Fragment identifiers are removed, and only the first navigation point for
// each file is included.
// Nested nav points' names prefixed with four spaces for each level of
// nesting. Throws `std::runtime_error` if unable to load `tocAbs`, if
// `<ncx>/<navMap>` is missing, or if there are no navigation points.
[[nodiscard]] auto getTOC(const std::filesystem::path& tocAbs) -> TocData;

// Parse all text and elements contained within `parent` recursively,
// appending result to `out`.
// The elements `<em>`, `<i>`, `<strong>`, `<b>`, `<code>`, `<br/>`, `<hr/>`,
// `<h1>` to `<h6>`, `<p>`, `<li>`, `<div>`, `<pre>`, `<table>`, `<caption>`,
// `<thead>`, `<tbody>`, `<tfoot>`, `<tr>`, `<th>`, `<td>`, `<section>`,
// `<article>`, `<aside>`, `<main>`, `<header>`, `<footer>`, `<blockquote>`,
// `<center>`, `<image/>`, and `<img/>` will be handled, all other elements
// will be ignored and traversed through. Semantic alignment classes, inline
// `text-align`, and legacy `align` attributes are preserved as internal layout
// markers. Bold, italic, underline, and text alignment from `stylesheet` rules
// and inline `style` attributes are applied to every element except headings
// and `<hr/>`, overriding built-in tag styling and alignment heuristics.
// Throws `std::runtime_error` if an `<img/>` lacks `src` or an `<image/>`
// lacks `xlink:href`.
auto parseContentElem(const tinyxml2::XMLElement* parent, std::string& out,
                      const std::filesystem::path& chapterAbs,
                      const Stylesheet& stylesheet = {}) -> void;

// Parse chapter content xhtml file using `parseContentElem()`,
// appending result to `out`.
// Stylesheets from `<link rel="stylesheet">` and `<style>` elements in the
// chapter's `<head>` are applied, missing stylesheets are ignored.
// Chapter's extraneous leading and trailing newlines, spaces, and non-breaking
// spaces are deleted. A red foreground colored `"---\n"` is appended to
// chapter text. Throws `std::runtime_error` if `<html>/<body>` is missing.
auto parseChapter(const std::filesystem::path& chapterAbs, std::string& out)
    -> void;

// Parse all chapters of epub, appending result to `out`.
// Mostly for testing purposes, getting the whole epub at once is inefficient.
auto dumpEpub(const std::filesystem::path& epubRootAbs, std::string& out)
    -> void;

// In `str`, expand the ugly unicode ellipses (…) into three normal dots (...)
// and escaped tab characters `(\t)` into four spaces.
auto expandEllipsesAndTabs(std::string& str) -> void;
