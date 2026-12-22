#include "ImportProvider.h"

namespace Scriptorium {

std::vector<ImportProvider> ImportProviders(Retrieve fixture)
{
    return {MakeAo3ImportProvider(std::move(fixture)), MakeRedditImportProvider(), MakeRoyalRoadImportProvider()};
}

}
