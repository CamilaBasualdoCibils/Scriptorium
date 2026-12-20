#pragma once

#include "Retrieval/Retriever.h"

namespace Scriptorium {

inline bool RedditUsesBrowserReadiness(std::string_view retriever)
{
    const auto* descriptor = FindRetriever(retriever);
    return descriptor && descriptor->pageReadiness;
}

inline PageReadinessPolicy RedditSearchReadiness()
{
    return {{{true, {
        {ReadinessKind::ElementPresent, {}, "shreddit-post"},
        {ReadinessKind::ElementPresent, {}, "article[data-testid=post-container]"},
        {ReadinessKind::ElementPresent, {}, "[data-testid=search-no-results]"},
        {ReadinessKind::ElementPresent, {}, "[data-testid=search-empty-state]"},
        {ReadinessKind::ElementPresent, {}, "input[name=jsc_token]"},
        {ReadinessKind::ElementPresent, {}, "[id=challenge-form]"},
    }}}};
}

inline PageReadinessPolicy RedditStoryReadiness()
{
    return {{{true, {
        {ReadinessKind::ElementPresent, {}, "[slot=text-body]"},
        {ReadinessKind::ElementPresent, {}, "[data-testid=post-content]"},
        {ReadinessKind::ElementPresent, {}, "input[name=jsc_token]"},
        {ReadinessKind::ElementPresent, {}, "[id=challenge-form]"},
    }}}};
}

}
