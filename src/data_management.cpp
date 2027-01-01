#include "data_management.hpp"
#include "epub_parser.hpp"
#include "miniz_cpp/miniz_cpp.hpp"
#include "tinyxml2/tinyxml2.hpp"
#include "tui.hpp"
#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace tinyxml2;
namespace fs = std::filesystem;

auto unzip(const fs::path& archiveAbs, const fs::path& destinationAbs) -> void {
  miniz_cpp::zip_file archive{archiveAbs.string()};
  archive.extractall(destinationAbs.string());
}

auto initConf(const fs::path& configFileAbs) -> void {
  XMLDocument configDoc{};
  configDoc.InsertFirstChild(configDoc.NewDeclaration());
  configDoc.InsertEndChild(configDoc.NewElement("conf"));

  fs::create_directories(configFileAbs.parent_path());
  if (configDoc.SaveFile(configFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{std::string{"error saving conf file: "}
                             + XMLDocument::ErrorIDToName(configDoc.ErrorID())};
  }
}

auto initLibrary(const fs::path& libraryFileAbs) -> void {
  XMLDocument libraryDoc{};
  libraryDoc.InsertFirstChild(libraryDoc.NewDeclaration());
  XMLElement* const libraryRoot{libraryDoc.NewElement("library")};
  libraryDoc.InsertEndChild(libraryRoot);
  XMLElement* const lastRead{libraryDoc.NewElement("last-read")};
  lastRead->SetAttribute("id", "");
  libraryRoot->InsertEndChild(lastRead);

  fs::create_directories(libraryFileAbs.parent_path());
  if (libraryDoc.SaveFile(libraryFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{
        std::string{"error saving library file: "}
        + XMLDocument::ErrorIDToName(libraryDoc.ErrorID())};
  }
}

auto readConfig(const fs::path& configFileAbs) -> ConfOpts {
  XMLDocument configDoc{};
  configDoc.LoadFile(configFileAbs.c_str());

  if (configDoc.Error()) {
    throw std::runtime_error{configDoc.ErrorStr()};
  }

  XMLElement* const rootElem{configDoc.FirstChildElement("conf")};
  if (rootElem == nullptr) {
    throw std::runtime_error{"root element `<conf>` missing in config file"};
  }

  // Write a default value for unfound options to support adding future
  // conf options without making users edit config file every time.
  if (rootElem->FirstChildElement("line-length") == nullptr) {
    rootElem->InsertEndChild(configDoc.NewElement("line-length"));
  }

  XMLElement* const lineLength{rootElem->FirstChildElement("line-length")};
  if (lineLength->Attribute("chars") == nullptr) {
    lineLength->SetAttribute("chars", 55);
  }

  int chars{0};
  lineLength->QueryIntAttribute("chars", &chars);
  if (chars <= 0) {
    throw std::runtime_error{"conf option `<line-length>` has invalid value"};
  }

  if (configDoc.SaveFile(configFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{std::string{"error saving conf file: "}
                             + XMLDocument::ErrorIDToName(configDoc.ErrorID())};
  }

  return {.lineLength = chars};
}

auto setConfigLineLength(const fs::path& configFileAbs, int chars) -> void {
  if (chars <= 0) {
    throw std::invalid_argument{"line length must be positive"};
  }

  XMLDocument configDoc{};
  configDoc.LoadFile(configFileAbs.c_str());
  if (configDoc.Error()) {
    throw std::runtime_error{configDoc.ErrorStr()};
  }

  XMLElement* const rootElem{configDoc.FirstChildElement("conf")};
  if (rootElem == nullptr) {
    throw std::runtime_error{"root element `<conf>` missing in config file"};
  }

  XMLElement* lineLength{rootElem->FirstChildElement("line-length")};
  if (lineLength == nullptr) {
    lineLength = configDoc.NewElement("line-length");
    rootElem->InsertEndChild(lineLength);
  }
  lineLength->SetAttribute("chars", chars);

  if (configDoc.SaveFile(configFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{std::string{"error saving conf file: "}
                             + XMLDocument::ErrorIDToName(configDoc.ErrorID())};
  }
}

auto getTruncatedSHA256Sum(const fs::path& fileAbs) -> std::string {
#ifdef __APPLE__
  const std::string sha256{execute(
      std::vector<std::string>{"shasum", "-a", "256", fileAbs.string()})};
#else
  const std::string sha256{
      execute(std::vector<std::string>{"sha256sum", fileAbs.string()})};
#endif
  return sha256.substr(0, 32); // 128 bits = 32 hex chars
}

auto getEpubInfo(std::string_view id, const fs::path& shareAbs) -> EpubInfo {
  const fs::path epubRootAbs{shareAbs / "epubworm/extracted_epubs" / id};
  const fs::path opfAbs{epubRootAbs / getOPFRel(epubRootAbs)};
  XMLDocument opf{};
  opf.LoadFile(opfAbs.c_str());
  if (opf.Error()) {
    throw std::runtime_error{opf.ErrorStr()};
  }

  const XMLElement* const metadata{getMetadata(opf)};
  return {.id = std::string{id},
          .title = getTitle(metadata),
          .author = getAuthor(metadata)};
}

auto findEpubById(XMLElement* libraryRoot, std::string_view idPrefix)
    -> XMLElement* {
  XMLElement* match{nullptr};
  for (XMLElement* epub{libraryRoot->FirstChildElement("epub")};
       epub != nullptr; epub = epub->NextSiblingElement("epub")) {
    if (const char* const epubId{epub->Attribute("id")};
        epubId != nullptr && std::string_view{epubId}.starts_with(idPrefix)) {
      if (match != nullptr) {
        return nullptr; // ambiguous prefix
      }
      match = epub;
    }
  }
  return match;
}

auto getUnambiguousEpubIdPrefix(const XMLElement* libraryRoot,
                                std::string_view id) -> std::string_view {
  std::size_t prefixLength{4};

  for (const XMLElement* epub{libraryRoot->FirstChildElement("epub")};
       epub != nullptr; epub = epub->NextSiblingElement("epub")) {
    const char* const epubIdAttr{epub->Attribute("id")};
    if (epubIdAttr == nullptr) {
      throw std::runtime_error{"`<epub>` element missing `id` attribute"};
    }

    const std::string_view epubId{epubIdAttr};
    if (epubId == id) {
      continue;
    }

    std::size_t commonLength{};
    while (commonLength < id.size() && commonLength < epubId.size()
           && id[commonLength] == epubId[commonLength]) {
      ++commonLength;
    }
    prefixLength =
        std::max(prefixLength, std::min(commonLength + 1, id.size()));
  }

  return id.substr(0, prefixLength);
}

auto queryEpubElem(const XMLElement* epub, const fs::path& shareAbs)
    -> std::pair<std::string, EpubProg> {
  const char* const id{epub->Attribute("id")};
  if (id == nullptr) {
    throw std::runtime_error{"epub entry missing `id` attribute"};
  }

  EpubProg prog{};
  double chapterProg{};
  const XMLError progErr{
      epub->QueryDoubleAttribute("chapter-progress", &chapterProg)};
  if (progErr == XML_NO_ATTRIBUTE) {
    throw std::runtime_error{"epub entry missing `chapter-progress` attribute"};
  }
  if (progErr != XML_SUCCESS) {
    throw std::runtime_error{
        "epub entry has invalid `chapter-progress` attribute"};
  }
  prog.chapterProg = chapterProg;

  if (const char* const openedChapter{epub->Attribute("opened-chapter")};
      openedChapter != nullptr && openedChapter[0] != '\0') {
    prog.chapterAbs =
        shareAbs / "epubworm/extracted_epubs" / id / openedChapter;
  }

  return {id, prog};
}

auto writeProgress(XMLElement* epub, const EpubProg& prog,
                   const fs::path& shareAbs) -> void {
  const char* const id{epub->Attribute("id")};
  if (id == nullptr) {
    throw std::runtime_error{"epub entry missing `id` attribute"};
  }

  epub->SetAttribute("chapter-progress", prog.chapterProg);

  if (prog.chapterAbs.empty()) {
    epub->SetAttribute("opened-chapter", "");
    return;
  }

  const fs::path epubRootAbs{shareAbs / "epubworm/extracted_epubs" / id};
  const fs::path openedChapter{prog.chapterAbs.lexically_relative(epubRootAbs)};
  epub->SetAttribute("opened-chapter", openedChapter.string().c_str());
}

auto setLastRead(XMLDocument& libraryDoc, std::string_view id) -> void {
  XMLElement* const libraryRoot{libraryDoc.FirstChildElement("library")};
  if (libraryRoot == nullptr) {
    throw std::runtime_error{
        "root element `<library>` missing in library file"};
  }
  XMLElement* const lastRead{libraryRoot->FirstChildElement("last-read")};
  if (lastRead == nullptr) {
    throw std::runtime_error{"`<last-read>` element missing in library file"};
  }
  lastRead->SetAttribute("id", std::string{id}.c_str());
}

auto getLastRead(const XMLDocument& libraryDoc) -> std::string {
  const XMLElement* const libraryRoot{libraryDoc.FirstChildElement("library")};
  if (libraryRoot == nullptr) {
    throw std::runtime_error{
        "root element `<library>` missing in library file"};
  }
  const XMLElement* const lastRead{libraryRoot->FirstChildElement("last-read")};
  if (lastRead == nullptr) {
    throw std::runtime_error{"`<last-read>` element missing in library file"};
  }
  const char* const id{lastRead->Attribute("id")};
  if (id == nullptr) {
    throw std::runtime_error{"`<last-read>` element missing `id` attribute"};
  }
  return id;
}

auto collectEpubPaths(const fs::path& path) -> std::vector<fs::path> {
  if (!fs::is_directory(path)) {
    return {path};
  }

  std::vector<fs::path> epubPaths{};
  for (const fs::directory_entry& entry : fs::recursive_directory_iterator{
           path, fs::directory_options::skip_permission_denied}) {
    if (entry.is_regular_file() && entry.path().extension() == ".epub") {
      epubPaths.push_back(entry.path());
    }
  }
  std::ranges::sort(epubPaths);
  return epubPaths;
}

auto addToLibrary(const fs::path& zippedEpubAbs, const fs::path& shareAbs)
    -> std::expected<EpubInfo, LibraryUpdateError> {
  const std::string id{getTruncatedSHA256Sum(zippedEpubAbs)};

  const fs::path libraryFileAbs{shareAbs / "epubworm/library.xml"};
  XMLDocument libraryDoc{};
  if (libraryDoc.LoadFile(libraryFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{
        std::string{"error loading library file: "}
        + XMLDocument::ErrorIDToName(libraryDoc.ErrorID())};
  }

  XMLElement* const libraryRoot{libraryDoc.FirstChildElement("library")};
  if (libraryRoot == nullptr) {
    throw std::runtime_error{
        "root element `<library>` missing in library file"};
  }

  // Check if epub already in library.
  if (findEpubById(libraryRoot, id) != nullptr) {
    return std::unexpected{LibraryUpdateError::alreadyInLibrary};
  }

  // Extract epub to its directory.
  const fs::path extractDest{shareAbs / "epubworm/extracted_epubs" / id};
  fs::create_directories(extractDest);
  EpubInfo info{};
  try {
    unzip(zippedEpubAbs, extractDest);
    info = getEpubInfo(id, shareAbs);
  }
  catch (...) {
    fs::remove_all(extractDest);
    throw;
  }

  // Add new `<epub>` entry.
  XMLElement* const epubElem{libraryDoc.NewElement("epub")};
  epubElem->SetAttribute("id", id.c_str());
  epubElem->SetAttribute("opened-chapter", "");
  epubElem->SetAttribute("chapter-progress", 0.0);
  libraryRoot->InsertEndChild(epubElem);

  if (libraryDoc.SaveFile(libraryFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{
        std::string{"error saving library file: "}
        + XMLDocument::ErrorIDToName(libraryDoc.ErrorID())};
  }

  return info;
}

auto deleteFromLibrary(std::string_view idPrefix, const fs::path& shareAbs)
    -> std::expected<EpubInfo, LibraryUpdateError> {
  const fs::path libraryFileAbs{shareAbs / "epubworm/library.xml"};
  XMLDocument libraryDoc{};
  if (libraryDoc.LoadFile(libraryFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{
        std::string{"error loading library file: "}
        + XMLDocument::ErrorIDToName(libraryDoc.ErrorID())};
  }

  XMLElement* const libraryRoot{libraryDoc.FirstChildElement("library")};
  if (libraryRoot == nullptr) {
    throw std::runtime_error{
        "root element `<library>` missing in library file"};
  }

  XMLElement* const lastRead{libraryRoot->FirstChildElement("last-read")};
  if (lastRead == nullptr) {
    throw std::runtime_error{"`<last-read>` element missing in library file"};
  }

  XMLElement* const epubElem{findEpubById(libraryRoot, idPrefix)};
  if (epubElem == nullptr) {
    return std::unexpected{LibraryUpdateError::notFoundOrAmbiguous};
  }

  const char* const id{epubElem->Attribute("id")};
  EpubInfo info{getEpubInfo(id, shareAbs)};

  // Delete the extracted epub directory.
  fs::remove_all(shareAbs / "epubworm/extracted_epubs" / id);

  // Reset `<last-read>` if it referenced the removed epub.
  if (const char* const lastReadId{lastRead->Attribute("id")};
      lastReadId != nullptr && std::string_view{lastReadId} == id) {
    lastRead->SetAttribute("id", "");
  }

  // Remove the `<epub>` entry.
  libraryRoot->DeleteChild(epubElem);

  if (libraryDoc.SaveFile(libraryFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{
        std::string{"error saving library file: "}
        + XMLDocument::ErrorIDToName(libraryDoc.ErrorID())};
  }

  return info;
}

auto clearLibrary(const fs::path& shareAbs) -> std::vector<EpubInfo> {
  const fs::path libraryFileAbs{shareAbs / "epubworm/library.xml"};
  XMLDocument libraryDoc{};
  if (libraryDoc.LoadFile(libraryFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{
        std::string{"error loading library file: "}
        + XMLDocument::ErrorIDToName(libraryDoc.ErrorID())};
  }

  XMLElement* const libraryRoot{libraryDoc.FirstChildElement("library")};
  if (libraryRoot == nullptr) {
    throw std::runtime_error{
        "root element `<library>` missing in library file"};
  }

  XMLElement* const lastRead{libraryRoot->FirstChildElement("last-read")};
  if (lastRead == nullptr) {
    throw std::runtime_error{"`<last-read>` element missing in library file"};
  }

  std::vector<EpubInfo> removed{};
  for (XMLElement* epub{libraryRoot->FirstChildElement("epub")};
       epub != nullptr; epub = epub->NextSiblingElement("epub")) {
    const char* const id{epub->Attribute("id")};
    if (id == nullptr) {
      throw std::runtime_error{"`<epub>` element missing `id` attribute"};
    }
    removed.emplace_back(getEpubInfo(id, shareAbs));
  }

  for (const EpubInfo& info : removed) {
    fs::remove_all(shareAbs / "epubworm/extracted_epubs" / info.id);
  }

  while (XMLElement* const epub{libraryRoot->FirstChildElement("epub")}) {
    libraryRoot->DeleteChild(epub);
  }
  lastRead->SetAttribute("id", "");

  if (libraryDoc.SaveFile(libraryFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{
        std::string{"error saving library file: "}
        + XMLDocument::ErrorIDToName(libraryDoc.ErrorID())};
  }

  return removed;
}

auto readEpubInLibrary(std::string_view idPrefix, const fs::path& shareAbs,
                       int desiredMaxLen) -> bool {
  const fs::path libraryFileAbs{shareAbs / "epubworm/library.xml"};
  XMLDocument libraryDoc{};
  if (libraryDoc.LoadFile(libraryFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{
        std::string{"error loading library file: "}
        + XMLDocument::ErrorIDToName(libraryDoc.ErrorID())};
  }

  XMLElement* const libraryRoot{libraryDoc.FirstChildElement("library")};
  if (libraryRoot == nullptr) {
    throw std::runtime_error{
        "root element `<library>` missing in library file"};
  }

  XMLElement* const epubElem{findEpubById(libraryRoot, idPrefix)};
  if (epubElem == nullptr) {
    return false;
  }

  const auto [id, iniProg]{queryEpubElem(epubElem, shareAbs)};
  const fs::path epubRootAbs{shareAbs / "epubworm/extracted_epubs" / id};

  enableRawMode();
  const EpubProg exitProg{displayEpub(iniProg, epubRootAbs, desiredMaxLen)};

  writeProgress(epubElem, exitProg, shareAbs);
  setLastRead(libraryDoc, id);

  if (libraryDoc.SaveFile(libraryFileAbs.c_str()) != XML_SUCCESS) {
    throw std::runtime_error{
        std::string{"error saving library file: "}
        + XMLDocument::ErrorIDToName(libraryDoc.ErrorID())};
  }

  return true;
}
