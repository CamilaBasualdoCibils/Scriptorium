#pragma once
#include "Retrieval/Retriever.h"

namespace Scriptorium {
class ChromiumRetriever final : public IRetriever
{
public:
    explicit ChromiumRetriever(bool fixture = false);
    RetrieverResult Retrieve(const RetrieverRequest& request) const override;

private:
    bool fixture_{};
};

bool ChromiumAvailable();
}
