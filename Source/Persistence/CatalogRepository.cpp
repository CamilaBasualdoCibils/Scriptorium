#include "CatalogRepository.h"

#include <algorithm>
#include <chrono>
#include <locale>
#include <future>

namespace Scriptorium {
namespace {

using namespace std::chrono_literals;
using namespace drogon::orm;
constexpr auto Library = "local";
constexpr unsigned PageSize = 24;

// Use a fixed UTF-8 locale for case conversion so catalog lookups do not depend
// on the server's environment. SQLite's built-in lower() covers only ASCII.
std::string Searchable(std::string_view text)
{
    if (text.empty()) return {};
    static const std::locale utf8("C.UTF-8");
    const auto& encoding = std::use_facet<std::codecvt<wchar_t, char, std::mbstate_t>>(utf8);
    std::wstring wide(text.size(), L'\0');
    std::mbstate_t state{};
    const char* inputEnd{};
    wchar_t* wideEnd{};
    if (encoding.in(state, text.data(), text.data() + text.size(), inputEnd,
                    wide.data(), wide.data() + wide.size(), wideEnd) != std::codecvt_base::ok ||
        inputEnd != text.data() + text.size())
        throw std::invalid_argument("Catalog text must be valid UTF-8.");
    std::use_facet<std::ctype<wchar_t>>(utf8).tolower(wide.data(), wideEnd);

    std::string folded(wide.size() * encoding.max_length(), '\0');
    state = {};
    const wchar_t* convertedEnd{};
    char* outputEnd{};
    if (encoding.out(state, wide.data(), wideEnd, convertedEnd,
                     folded.data(), folded.data() + folded.size(), outputEnd) != std::codecvt_base::ok ||
        convertedEnd != wideEnd)
        throw std::runtime_error("Could not encode catalog search text.");
    folded.resize(outputEnd - folded.data());
    return folded;
}

std::string CompactJson(const Json::Value& value)
{
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    return Json::writeString(writer, value);
}

Json::Value ReadJson(const Field& field)
{
    Json::CharReaderBuilder builder;
    const std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    const auto text = field.as<std::string>();
    Json::Value result;
    if (!reader->parse(text.data(), text.data() + text.size(), &result, nullptr))
        throw std::runtime_error("Invalid catalog metadata in database.");
    return result;
}

std::string StorySelect()
{
    return R"sql(SELECT s.*, l.story_id IS NOT NULL AS in_library,
        (SELECT json_group_array(json_object(
            'publicationId', p.id, 'retrievedAt', p.retrieved_at, 'metadata', json(p.metadata)
        )) FROM (SELECT * FROM publications WHERE story_id = s.id ORDER BY id) p) AS publications
        FROM stories s LEFT JOIN library_stories l ON l.story_id = s.id AND l.library_id = ?)sql";
}

Json::Value Story(const Row& row)
{
    Json::Value value;
    value["storyId"] = row["id"].as<std::string>();
    value["title"] = row["title"].as<std::string>();
    value["authors"] = ReadJson(row["authors"]);
    for (const auto* field : {"description", "status"})
        if (!row[field].isNull()) value[field] = row[field].as<std::string>();
        else value[field] = Json::Value{};
    value["updatedAt"] = row["updated_at"].isNull() ? Json::Value{} : Json::Value(row["updated_at"].as<std::string>());
    value["createdAt"] = row["created_at"].as<std::string>();
    value["inLibrary"] = row["in_library"].as<int>() != 0;
    value["publications"] = ReadJson(row["publications"]);
    return value;
}

template<class Action>
auto Commit(DbClient& client, Action action)
{
    auto committed = std::make_shared<std::promise<bool>>();
    auto outcome = committed->get_future();
    auto transaction = client.newTransaction([committed](bool ok) { committed->set_value(ok); },
                                             TransactionType::Immediate);
    try
    {
        auto result = action(*transaction);
        transaction.reset();
        if (outcome.wait_for(20s) != std::future_status::ready || !outcome.get())
            throw std::runtime_error("Catalog transaction did not commit.");
        return result;
    }
    catch (...)
    {
        if (transaction) transaction->rollback();
        throw;
    }
}

void InsertMembership(DbClient& client, const std::string& story)
{
    client.execSqlSync("INSERT INTO library_stories(library_id, story_id) VALUES (?, ?) "
                       "ON CONFLICT(library_id, story_id) DO NOTHING", Library, story);
}

} // namespace

Json::Value CatalogRepository::List(const CatalogQuery& query) const
{
    const auto text = Searchable(query.text);
    const auto rows = client_.execSqlSync(
        "WITH filtered AS (" + StorySelect() + R"sql(
            WHERE (? = 0 OR l.story_id IS NOT NULL)
                AND (? = '' OR s.status = ?)
                AND (? = '' OR instr(s.searchable_title, ?) > 0 OR EXISTS (
                    SELECT 1 FROM json_each(s.searchable_authors) a WHERE instr(a.value, ?) > 0
                )))
        SELECT * FROM filtered
        ORDER BY )sql" + (query.titleOrder ? "searchable_title, id" : "coalesce(updated_at, created_at) DESC, id") +
        " LIMIT ? OFFSET ?",
        Library, query.libraryOnly ? 1 : 0, query.status, query.status,
        text, text, text, PageSize + 1, (query.page - 1) * PageSize);
    Json::Value result;
    result["stories"] = Json::Value(Json::arrayValue);
    for (std::size_t i = 0; i < std::min<std::size_t>(rows.size(), PageSize); ++i)
        result["stories"].append(Story(rows[i]));
    result["nextPage"] = rows.size() > PageSize ? Json::Value(query.page + 1) : Json::Value{};
    if (query.libraryOnly)
        result["libraryCount"] = client_.execSqlSync(
            "SELECT count(*) FROM library_stories WHERE library_id = ?", Library)[0][0].as<unsigned>();
    return result;
}

std::optional<Json::Value> CatalogRepository::Relationships(StoryID id) const
{
    const auto story = id.String();
    if (client_.execSqlSync("SELECT id FROM stories WHERE id = ?", story).empty()) return std::nullopt;
    // Two indexed works can be connected by an explicitly listed series
    // membership. Membership supplies no narrative ordering or sequel claim.
    const auto rows = client_.execSqlSync(R"sql(
        WITH series AS (
            SELECT DISTINCT entry.value ->> '$.url' AS url, entry.value ->> '$.name' AS name
            FROM publications p, json_each(p.metadata, '$.series') entry
            WHERE p.story_id = ?
        )
        SELECT s.id, s.title, series.url, series.name, min(p.canonical_url) AS original_url
        FROM publications p
        JOIN stories s ON s.id = p.story_id
        JOIN json_each(p.metadata, '$.series') entry
        JOIN series ON series.url = entry.value ->> '$.url'
        WHERE s.id <> ?
        GROUP BY s.id, s.title, series.url, series.name
        ORDER BY s.title COLLATE NOCASE, s.id, series.url
        LIMIT 41
    )sql", story, story);
    Json::Value result;
    result["links"] = Json::Value(Json::arrayValue);
    for (std::size_t i = 0; i < std::min<std::size_t>(rows.size(), 40); ++i)
    {
        const auto row = rows[i];
        Json::Value link;
        link["storyId"] = row["id"].as<std::string>();
        link["title"] = row["title"].as<std::string>();
        link["seriesUrl"] = row["url"].as<std::string>();
        link["seriesName"] = row["name"].as<std::string>();
        link["originalUrl"] = row["original_url"].as<std::string>();
        result["links"].append(std::move(link));
    }
    result["truncated"] = rows.size() > 40;
    return result;
}

Json::Value CatalogRepository::Import(const PublicationMetadata& metadata, const std::string& retrievedAt, std::optional<std::string> providerId) const
{
    return Commit(client_, [&](DbClient& transaction) {
        if (providerId)
        {
            const auto eligible = transaction.execSqlSync(
                "SELECT 1 FROM source_instances WHERE provider_id = ? AND provider_type = ? AND enabled = 1 AND direct_import = 1 AND archived_configuration = 0 AND configuration_conflict = 0",
                *providerId, metadata.providerType);
            if (eligible.empty()) throw std::runtime_error("The import provider is no longer available.");
        }
        const auto rows = transaction.execSqlSync(
            "SELECT id, story_id FROM publications WHERE provider_type = ? AND external_id = ?",
            metadata.providerType, metadata.externalId);
        const auto serialized = SerializeMetadata(metadata);
        const auto storyId = rows.empty() ? StoryID::Create().String() : rows[0]["story_id"].as<std::string>();
        const auto publicationId = rows.empty() ? PublicationID::Create().String() : rows[0]["id"].as<std::string>();
        if (rows.empty())
        {
            Json::Value searchAuthors(Json::arrayValue);
            for (const auto& author : metadata.authors) searchAuthors.append(Searchable(author));
            transaction.execSqlSync("INSERT INTO stories(id,title,authors,description,status,updated_at,searchable_title,searchable_authors) "
                "VALUES (?,?,?,?,?,?,?,?)", storyId, metadata.title, CompactJson(serialized["authors"]),
                metadata.description, metadata.status, metadata.updatedAt, Searchable(metadata.title), CompactJson(searchAuthors));
            transaction.execSqlSync("INSERT INTO publications(id,story_id,provider_type,external_id,canonical_url,metadata,retrieved_at,provider_id) "
                "VALUES (?,?,?,?,?,?,?,?)", publicationId, storyId, metadata.providerType, metadata.externalId,
                metadata.canonicalUrl, CompactJson(serialized), retrievedAt, providerId);
        }
        else
        {
            transaction.execSqlSync("UPDATE publications SET metadata = ?, retrieved_at = ? WHERE id = ? AND retrieved_at < ?",
                CompactJson(serialized), retrievedAt, publicationId, retrievedAt);
        }
        if (providerId) transaction.execSqlSync("UPDATE publications SET provider_id = coalesce(provider_id, ?) WHERE id = ?", providerId, publicationId);
        const auto alreadyInLibrary = transaction.execSqlSync(
            "SELECT EXISTS(SELECT 1 FROM library_stories WHERE library_id = ? AND story_id = ?)",
            Library, storyId)[0][0].as<int>() != 0;
        InsertMembership(transaction, storyId);
        auto result = Story(transaction.execSqlSync(StorySelect() + " WHERE s.id = ?", Library, storyId)[0]);
        result["publicationId"] = publicationId;
        result["alreadyInLibrary"] = alreadyInLibrary;
        return result;
    });
}

std::optional<Json::Value> CatalogRepository::AddToLibrary(StoryID id) const
{
    return Commit(client_, [&](DbClient& transaction) -> std::optional<Json::Value> {
        const auto story = id.String();
        auto rows = transaction.execSqlSync(StorySelect() + " WHERE s.id = ?", Library, story);
        if (rows.empty()) return std::nullopt;
        auto result = Story(rows[0]);
        result["alreadyInLibrary"] = result["inLibrary"];
        InsertMembership(transaction, story);
        result["inLibrary"] = true;
        return result;
    });
}

} // namespace Scriptorium
