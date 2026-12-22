#pragma once

#include "Catalog/PublicationMetadata.h"
#include "Retrieval/RobotsPolicyService.h"

namespace Scriptorium {

struct Ao3WorkReference {
    std::string externalId;
    std::string canonicalUrl;
    std::string retrievalUrl;
};

std::optional<Ao3WorkReference> DetectAo3Work(const std::string& url);
PublicationMetadata ParseAo3Metadata(const Ao3WorkReference& work, const RetrieverResponse& page);

class Ao3SourceProvider {
public:
    explicit Ao3SourceProvider(Retrieve policyFixture = {});
    PublicationMetadata Analyze(const Ao3WorkReference& work, const Retrieve& retrieve,
                                std::stop_token cancellation, const RetrievalOptions& options = {});
private:
    // Called serially by the import worker.
    std::unique_ptr<RobotsPolicyService> fixtureRobots_;
    RobotsPolicyService* robots_;
    std::chrono::steady_clock::time_point retryAt_{};
};

} // namespace Scriptorium
