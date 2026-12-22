#pragma once

#include "Catalog/PublicationMetadata.h"
#include "Inference/Analysis.h"
#include "Settings/SourceInstance.h"
#include "Retrieval/Retriever.h"

namespace Scriptorium {

enum class UrlMatch { None, PlatformOnly, Supported };

struct ImportAnalysisContext {
    const SourceSettings& settings;
    AnalysisModel model;
    AnalysisLimits limits;
};

struct ImportProvider {
    std::string_view type;
    std::string_view name;
    std::function<UrlMatch(std::string_view, const std::string&)> match;
    std::function<PublicationMetadata(const std::string&, const Retrieve&, std::stop_token,
                                      const ImportAnalysisContext&)> analyze;
    std::function<bool(const SourceSettings&)> acceptsInstance;
};

class ImportFailure : public std::runtime_error {
public:
    ImportFailure(std::string code, std::string message)
        : std::runtime_error(std::move(message)), code(std::move(code)) {}
    const std::string code;
};

std::vector<ImportProvider> ImportProviders(Retrieve fixture);
ImportProvider MakeAo3ImportProvider(Retrieve fixture);
ImportProvider MakeRedditImportProvider();
ImportProvider MakeRoyalRoadImportProvider();

}
