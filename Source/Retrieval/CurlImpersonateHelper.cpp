#include "RetrieverWire.h"
#include "RetrievalProcessLogging.h"

#include <iostream>
#include <memory>

int main()
{
    using namespace Scriptorium;
    ConfigureRetrievalProcessLogging();
    // Bound the private IPC input before invoking any native transport.
    std::string input;
    char bytes[8192];
    while (std::cin.read(bytes, sizeof(bytes)) || std::cin.gcount())
    {
        input.append(bytes, static_cast<std::size_t>(std::cin.gcount()));
        if (input.size() > 3 * 1024 * 1024) return 1;
    }
    try
    {
        Json::CharReaderBuilder builder;
        std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
        Json::Value json;
        if (!reader->parse(input.data(), input.data() + input.size(), &json, nullptr)) return 1;
        const auto request = DecodeRequest(json);
        const auto result = MakeCurlBackend(true, json["fixture"].asBool())(request);
        Json::StreamWriterBuilder writer;
        writer["indentation"] = "";
        std::cout << Json::writeString(writer, EncodeResult(result));
        return std::cout.good() ? 0 : 1;
    }
    catch (const std::exception&) { return 1; }
}
