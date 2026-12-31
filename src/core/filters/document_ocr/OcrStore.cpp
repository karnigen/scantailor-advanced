// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "OcrStore.h"

#include <sqlite3.h>
#include <QCryptographicHash>
#include <QDir>
#include <QDomDocument>
#include <QFileInfo>
#include <QtGlobal>

#include <memory>

#include "PathUtils.h"
#include "ProjectBackup.h"

namespace document_ocr {
namespace {
constexpr int kSchemaVersion = 1;

struct Database {
  sqlite3* handle = nullptr;

  ~Database() {
    if (handle) {
      sqlite3_close(handle);
    }
  }
};

struct Statement {
  sqlite3_stmt* handle = nullptr;

  ~Statement() {
    if (handle) {
      sqlite3_finalize(handle);
    }
  }
};

bool execSql(sqlite3* database, const char* sql, QString* errorMessage);

class Transaction {
 public:
  explicit Transaction(sqlite3* database) : m_database(database) {}

  ~Transaction() {
    if (m_active) {
      sqlite3_exec(m_database, "ROLLBACK", nullptr, nullptr, nullptr);
    }
  }

  bool begin(QString* errorMessage) {
    m_active = execSql(m_database, "BEGIN IMMEDIATE", errorMessage);
    return m_active;
  }

  bool commit(QString* errorMessage) {
    if (!execSql(m_database, "COMMIT", errorMessage)) {
      return false;
    }
    m_active = false;
    return true;
  }

 private:
  sqlite3* m_database;
  bool m_active = false;
};

bool setError(QString* errorMessage, const QString& message) {
  if (errorMessage) {
    *errorMessage = message;
  }
  return false;
}

bool execSql(sqlite3* database, const char* sql, QString* errorMessage) {
  char* error = nullptr;
  const int result = sqlite3_exec(database, sql, nullptr, nullptr, &error);
  if (result == SQLITE_OK) {
    return true;
  }
  const QString message = QString::fromUtf8(error ? error : sqlite3_errmsg(database));
  sqlite3_free(error);
  return setError(errorMessage, message);
}

bool openDatabase(const std::filesystem::path& projectFilePath,
                  const int flags,
                  Database& database,
                  QString* errorMessage) {
  const QByteArray path = core::toQString(projectOcrSidecarPath(projectFilePath)).toUtf8();
  const int result = sqlite3_open_v2(path.constData(), &database.handle, flags, nullptr);
  if (result != SQLITE_OK) {
    const QString message = database.handle ? QString::fromUtf8(sqlite3_errmsg(database.handle))
                                            : QStringLiteral("SQLite could not allocate a database handle.");
    return setError(errorMessage, QStringLiteral("%1: %2").arg(QString::fromUtf8(path), message));
  }
  sqlite3_busy_timeout(database.handle, 5000);
  return true;
}

bool readSchemaVersion(sqlite3* database, int& version, QString* errorMessage) {
  Statement statement;
  int result = sqlite3_prepare_v2(database, "PRAGMA user_version", -1, &statement.handle, nullptr);
  if (result != SQLITE_OK) {
    return setError(errorMessage, QString::fromUtf8(sqlite3_errmsg(database)));
  }
  result = sqlite3_step(statement.handle);
  if (result != SQLITE_ROW) {
    return setError(errorMessage, QString::fromUtf8(sqlite3_errmsg(database)));
  }
  version = sqlite3_column_int(statement.handle, 0);
  return true;
}

bool ensureSchema(sqlite3* database, QString* errorMessage) {
  int version = 0;
  if (!readSchemaVersion(database, version, errorMessage)) {
    return false;
  }
  if (version != 0 && version != kSchemaVersion) {
    return setError(errorMessage, QStringLiteral("Unsupported OCR database schema version %1.").arg(version));
  }
  if (!execSql(database,
               "CREATE TABLE IF NOT EXISTS ocr_pages ("
               "page_key TEXT PRIMARY KEY NOT NULL,"
               "revision INTEGER NOT NULL,"
               "payload BLOB NOT NULL)",
               errorMessage)) {
    return false;
  }
  return version == kSchemaVersion || execSql(database, "PRAGMA user_version=1", errorMessage);
}

QByteArray serializePage(const Page& page) {
  QDomDocument document;
  document.appendChild(toXml(page, document));
  return qCompress(document.toByteArray(-1));
}
}  // namespace

QString pageStorageKey(const PageId& pageId, const std::filesystem::path& projectFilePath) {
  QString imagePath = QFileInfo(core::toQString(pageId.imageId().filePath())).absoluteFilePath();
  if (!projectFilePath.empty()) {
    const QString projectDirectory = QFileInfo(core::toQString(projectFilePath)).absolutePath();
    imagePath = QDir::cleanPath(QDir(projectDirectory).relativeFilePath(imagePath));
  }
  QByteArray identity = imagePath.toUtf8();
  identity.append('\0');
  identity.append(QByteArray::number(pageId.imageId().page()));
  identity.append('\0');
  identity.append(pageId.subPageAsString().toUtf8());
  return QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex());
}

bool saveSidecar(const std::filesystem::path& projectFilePath,
                 const std::vector<StoreEntry>& pages,
                 QString* errorMessage) {
  if (errorMessage) {
    errorMessage->clear();
  }
  Database database;
  if (!openDatabase(projectFilePath, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, database,
                    errorMessage)) {
    return false;
  }
  Transaction transaction(database.handle);
  if (!transaction.begin(errorMessage) || !ensureSchema(database.handle, errorMessage)
      || !execSql(database.handle, "CREATE TEMP TABLE current_ocr_pages (page_key TEXT PRIMARY KEY NOT NULL)",
                  errorMessage)) {
    return false;
  }

  Statement addCurrentKey;
  int result = sqlite3_prepare_v2(database.handle, "INSERT INTO current_ocr_pages(page_key) VALUES(?1)", -1,
                                  &addCurrentKey.handle, nullptr);
  if (result != SQLITE_OK) {
    return setError(errorMessage, QString::fromUtf8(sqlite3_errmsg(database.handle)));
  }
  Statement existingRevision;
  result = sqlite3_prepare_v2(database.handle, "SELECT revision FROM ocr_pages WHERE page_key=?1", -1,
                              &existingRevision.handle, nullptr);
  if (result != SQLITE_OK) {
    return setError(errorMessage, QString::fromUtf8(sqlite3_errmsg(database.handle)));
  }
  Statement upsertPage;
  result
      = sqlite3_prepare_v2(database.handle,
                           "INSERT INTO ocr_pages(page_key, revision, payload) VALUES(?1, ?2, ?3) "
                           "ON CONFLICT(page_key) DO UPDATE SET revision=excluded.revision, payload=excluded.payload "
                           "WHERE ocr_pages.revision != excluded.revision OR ocr_pages.payload != excluded.payload",
                           -1, &upsertPage.handle, nullptr);
  if (result != SQLITE_OK) {
    return setError(errorMessage, QString::fromUtf8(sqlite3_errmsg(database.handle)));
  }

  for (const StoreEntry& entry : pages) {
    if (entry.key.isEmpty() || entry.page.revision < 0) {
      return setError(errorMessage, QStringLiteral("Invalid OCR sidecar page key or revision."));
    }
    const QByteArray key = entry.key.toUtf8();
    sqlite3_reset(addCurrentKey.handle);
    sqlite3_clear_bindings(addCurrentKey.handle);
    sqlite3_bind_text(addCurrentKey.handle, 1, key.constData(), static_cast<int>(key.size()), SQLITE_TRANSIENT);
    if (sqlite3_step(addCurrentKey.handle) != SQLITE_DONE) {
      return setError(errorMessage, QString::fromUtf8(sqlite3_errmsg(database.handle)));
    }

    sqlite3_reset(existingRevision.handle);
    sqlite3_clear_bindings(existingRevision.handle);
    sqlite3_bind_text(existingRevision.handle, 1, key.constData(), static_cast<int>(key.size()), SQLITE_TRANSIENT);
    const int existingResult = sqlite3_step(existingRevision.handle);
    if (existingResult != SQLITE_ROW && existingResult != SQLITE_DONE) {
      return setError(errorMessage, QString::fromUtf8(sqlite3_errmsg(database.handle)));
    }
    const bool unchanged
        = existingResult == SQLITE_ROW && sqlite3_column_int64(existingRevision.handle, 0) == entry.page.revision;
    sqlite3_reset(existingRevision.handle);
    if (unchanged) {
      continue;
    }

    const QByteArray payload = serializePage(entry.page);
    sqlite3_reset(upsertPage.handle);
    sqlite3_clear_bindings(upsertPage.handle);
    sqlite3_bind_text(upsertPage.handle, 1, key.constData(), static_cast<int>(key.size()), SQLITE_TRANSIENT);
    sqlite3_bind_int64(upsertPage.handle, 2, entry.page.revision);
    sqlite3_bind_blob(upsertPage.handle, 3, payload.constData(), static_cast<int>(payload.size()), SQLITE_TRANSIENT);
    if (sqlite3_step(upsertPage.handle) != SQLITE_DONE) {
      return setError(errorMessage, QString::fromUtf8(sqlite3_errmsg(database.handle)));
    }
  }

  if (!execSql(database.handle, "DELETE FROM ocr_pages WHERE page_key NOT IN (SELECT page_key FROM current_ocr_pages)",
               errorMessage)) {
    return false;
  }
  return transaction.commit(errorMessage);
}

std::optional<Page> loadSidecarPage(const std::filesystem::path& projectFilePath,
                                    const QString& key,
                                    const qint64 expectedRevision,
                                    QString* errorMessage) {
  if (errorMessage) {
    errorMessage->clear();
  }
  Database database;
  if (!openDatabase(projectFilePath, SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, database, errorMessage)) {
    return std::nullopt;
  }
  int schemaVersion = 0;
  if (!readSchemaVersion(database.handle, schemaVersion, errorMessage)) {
    return std::nullopt;
  }
  if (schemaVersion != kSchemaVersion) {
    setError(errorMessage, QStringLiteral("Unsupported OCR database schema version %1.").arg(schemaVersion));
    return std::nullopt;
  }

  Statement statement;
  const int prepareResult = sqlite3_prepare_v2(
      database.handle, "SELECT revision, payload FROM ocr_pages WHERE page_key=?1", -1, &statement.handle, nullptr);
  if (prepareResult != SQLITE_OK) {
    setError(errorMessage, QString::fromUtf8(sqlite3_errmsg(database.handle)));
    return std::nullopt;
  }
  const QByteArray encodedKey = key.toUtf8();
  sqlite3_bind_text(statement.handle, 1, encodedKey.constData(), encodedKey.size(), SQLITE_TRANSIENT);
  const int result = sqlite3_step(statement.handle);
  if (result != SQLITE_ROW) {
    setError(errorMessage, result == SQLITE_DONE ? QStringLiteral("OCR sidecar has no data for a referenced page.")
                                                 : QString::fromUtf8(sqlite3_errmsg(database.handle)));
    return std::nullopt;
  }
  const qint64 storedRevision = sqlite3_column_int64(statement.handle, 0);
  if (storedRevision != expectedRevision) {
    setError(errorMessage, QStringLiteral("OCR sidecar revision does not match the project reference."));
    return std::nullopt;
  }
  const auto* payloadData = static_cast<const char*>(sqlite3_column_blob(statement.handle, 1));
  const int payloadSize = sqlite3_column_bytes(statement.handle, 1);
  if (!payloadData || payloadSize <= 0) {
    setError(errorMessage, QStringLiteral("OCR sidecar contains an empty page payload."));
    return std::nullopt;
  }
  const QByteArray xml = qUncompress(QByteArray(payloadData, payloadSize));
  if (xml.isEmpty()) {
    setError(errorMessage, QStringLiteral("OCR sidecar contains an empty or invalid compressed page."));
    return std::nullopt;
  }
  QDomDocument document;
  QString parseError;
  int errorLine = 0;
  int errorColumn = 0;
  bool parsed = false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
  const QDomDocument::ParseResult parseResult = document.setContent(xml);
  parsed = static_cast<bool>(parseResult);
  parseError = parseResult.errorMessage;
  errorLine = static_cast<int>(parseResult.errorLine);
  errorColumn = static_cast<int>(parseResult.errorColumn);
#else
  parsed = document.setContent(xml, &parseError, &errorLine, &errorColumn);
#endif
  if (!parsed) {
    setError(
        errorMessage,
        QStringLiteral("OCR sidecar page XML is invalid at %1:%2: %3").arg(errorLine).arg(errorColumn).arg(parseError));
    return std::nullopt;
  }
  const auto page = fromXml(document.documentElement());
  if (!page || page->revision != expectedRevision) {
    setError(errorMessage, QStringLiteral("OCR sidecar page data is invalid or has a mismatched revision."));
    return std::nullopt;
  }
  return page;
}
}  // namespace document_ocr
