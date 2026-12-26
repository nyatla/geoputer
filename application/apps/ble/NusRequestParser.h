#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace geoputer::ble {

class NusRequestParser {
public:
    static constexpr size_t MaxRequestBytes = 8192;
    static constexpr unsigned MaxDepth = 16;
    static constexpr size_t MaxOpenObjectKeys = 256;

    enum class Result : uint8_t { Waiting, Empty, Ready, ParseError, InvalidRequest, InvalidParams, TooLong };
    struct Request {
        struct Parameters {
            struct File {
                std::string_view directory, cursor, limit, id, version, index, offset, length, count;
                std::string_view path, to, total;
                bool mutationEmpty() const { return path.empty() && to.empty() && total.empty(); }
                bool empty() const {
                    return mutationEmpty() && directory.empty() && cursor.empty() && limit.empty() &&
                           id.empty() && version.empty() && index.empty() && offset.empty() && length.empty() && count.empty();
                }
            } file;
            struct Binary {
                std::string_view mode, format;
                bool present = false;
                bool other = false;
            } binary;
            struct Dataset {
                std::string_view id, rev;
                bool present = false;
            } dataset;
            std::string_view codes;
            bool regionEmpty() const { return !dataset.present && codes.empty(); }
            std::string_view latitude, longitude, points, width, height, encoding;
            bool rectEmpty() const { return width.empty() && height.empty() && encoding.empty(); }
            bool geoEmpty() const { return latitude.empty() && longitude.empty() && points.empty() && rectEmpty(); }
            std::string_view topics, interval, subscription, target, session;
            bool other = false;
            bool empty() const {
                return !other && !binary.present && file.empty() && geoEmpty() && regionEmpty() && liveControlEmpty();
            }
            bool liveControlEmpty() const {
                return topics.empty() && interval.empty() && subscription.empty() && target.empty() && session.empty();
            }
        } parameters;
        std::string_view method;
        std::string_view params;
        std::string_view id; // Validated JSON token, including quotes for a string ID.
        bool slash = false;
    };

    // The CDC caller can supply storage for the additional dataset field.
    static Result parseJson(std::string_view text, Request& request, std::string_view* dataset_wordbook = nullptr);
    Result feed(char byte);
    void reset();
    const Request& request() const { return request_; }

private:
    Result parse();
    std::array<char, MaxRequestBytes> line_{};
    size_t size_ = 0;
    Request request_{};
    bool ended_ = false;
    bool pending_cr_ = false;
};

} // namespace geoputer::ble
