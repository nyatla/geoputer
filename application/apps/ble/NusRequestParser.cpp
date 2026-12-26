#include "NusRequestParser.h"

#include "../../utils/Utf8.h"

namespace geoputer::ble {
namespace {

using Result = NusRequestParser::Result;
using Request = NusRequestParser::Request;

bool blank(char ch) { return ch == ' ' || ch == '\t'; }
bool digit(char ch) { return ch >= '0' && ch <= '9'; }
bool lower(char ch) { return ch >= 'a' && ch <= 'z'; }

class JsonRequestReader {
public:
    JsonRequestReader(std::string_view text, std::string_view* dataset_wordbook) : text_(text), dataset_wordbook_(dataset_wordbook) {}

    Result read(Request& request) {
        if (!object(1, &request)) return Result::ParseError;
        skipWhitespace();
        if (pos_ != text_.size()) return Result::ParseError;
        if (!version_ok_ || request.method.empty() || request.id.empty()) return Result::InvalidRequest;
        return params_ok_ ? Result::Ready : Result::InvalidParams;
    }

private:
    void skipWhitespace() {
        while (pos_ < text_.size() && (blank(text_[pos_]) || text_[pos_] == '\r')) ++pos_;
    }

    char peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }

    bool take(char ch) {
        if (peek() != ch) return false;
        ++pos_;
        return true;
    }

    bool string() {
        if (!take('"')) return false;
        while (pos_ < text_.size()) {
            const char ch = text_[pos_++];
            if (ch == '"') return true;
            if (static_cast<unsigned char>(ch) < 0x20) return false;
            if (ch == '\\') {
                if (pos_ == text_.size() || std::string_view("\\\"/bfnrt").find(text_[pos_++]) == std::string_view::npos)
                    return false;
            }
        }
        return false;
    }

    bool literal(std::string_view word) {
        if (text_.substr(pos_, word.size()) != word) return false;
        pos_ += word.size();
        return true;
    }

    bool integer() {
        take('-');
        if (!digit(peek())) return false;
        if (take('0')) return true;
        do { ++pos_; } while (digit(peek()));
        return true;
    }

    bool value(unsigned depth) {
        switch (peek()) {
            case '{': return object(depth + 1, nullptr);
            case '[': return array(depth + 1);
            case '"': return string();
            case 't': return literal("true");
            case 'f': return literal("false");
            case 'n': return literal("null");
            default: return integer();
        }
    }

    bool array(unsigned depth) {
        if (depth > maxDepth() || !take('[')) return false;
        skipWhitespace();
        if (take(']')) return true;
        do {
            skipWhitespace();
            if (!value(depth)) return false;
            skipWhitespace();
        } while (take(','));
        return take(']');
    }

    bool object(unsigned depth, Request* request, Request::Parameters* params = nullptr,
                bool dataset_fields = false, Request::Parameters::Binary* binary = nullptr) {
        if (depth > maxDepth() || !take('{')) return false;
        skipWhitespace();
        if (take('}')) return true;
        const auto first_key = key_count_;
        do {
            skipWhitespace();
            const auto start = pos_ + 1;
            if (!string()) return false;
            const auto key = text_.substr(start, pos_ - start - 1);
            if (!rememberKey(first_key, start, key)) return false;
            skipWhitespace();
            if (!take(':')) return false;
            skipWhitespace();
            const auto value_start = pos_;
            if (request && key == "params" && peek() == '{') {
                if (!object(depth + 1, nullptr, &request->parameters)) return false;
            } else if (params && !dataset_fields && key == "dataset" && peek() == '{') {
                params->dataset.present = true;
                if (!object(depth + 1, nullptr, params, true)) return false;
                skipWhitespace();
                continue;
            } else if (params && !dataset_fields && key == "binary") {
                params->binary.present = true;
                if (peek() == '{') {
                    if (!object(depth + 1, nullptr, nullptr, false, &params->binary)) return false;
                } else if (!value(depth)) return false;
                skipWhitespace();
                continue;
            } else if (!value(depth)) return false;
            const auto token = text_.substr(value_start, pos_ - value_start);
            if (request) readField(*request, key, token);
            if (binary) {
                if (key == "mode") binary->mode = token;
                else if (key == "format") binary->format = token;
                else binary->other = true;
            } else if (dataset_fields) {
                if (key == "id") params->dataset.id = token;
                else if (key == "rev") params->dataset.rev = token;
                else if (key == "wordbook" && dataset_wordbook_) *dataset_wordbook_ = token;
                else params->other = true;
            } else if (params) {
                if (key == "codes") params->codes = token;
                else if (key == "topics") params->topics = token;
                else if (key == "interval") params->interval = token;
                else if (key == "subscription") params->subscription = token;
                else if (key == "state") params->target = token;
                else if (key == "session") params->session = token;
                else if (key == "path") params->file.path = token;
                else if (key == "to") params->file.to = token;
                else if (key == "total") params->file.total = token;
                else if (key == "directory") params->file.directory = token;
                else if (key == "cursor") params->file.cursor = token;
                else if (key == "limit") params->file.limit = token;
                else if (key == "file") params->file.id = token;
                else if (key == "version") params->file.version = token;
                else if (key == "index") params->file.index = token;
                else if (key == "offset") params->file.offset = token;
                else if (key == "length") params->file.length = token;
                else if (key == "count") params->file.count = token;
                else if (key == "lat") params->latitude = token;
                else if (key == "lon") params->longitude = token;
                else if (key == "points") params->points = token;
                else if (key == "width") params->width = token;
                else if (key == "height") params->height = token;
                else if (key == "encoding") params->encoding = token;
                else params->other = true;
            }
            skipWhitespace();
        } while (take(','));
        key_count_ = first_key;
        return take('}');
    }

    // CDC accepts only a shallow command envelope on the UI task's stack.
    unsigned maxDepth() const { return dataset_wordbook_ ? 4 : NusRequestParser::MaxDepth; }

    bool rememberKey(size_t first, size_t offset, std::string_view key) {
        if (key.empty() || !lower(key.front()) || key_count_ == keys_.size()) return false;
        for (char ch : key) {
            if (!lower(ch) && !digit(ch) && ch != '_') return false;
        }
        for (size_t i = first; i < key_count_; ++i) {
            const auto start = keys_[i];
            if (text_.substr(start, key.size()) == key && text_[start + key.size()] == '"') return false;
        }
        keys_[key_count_++] = static_cast<uint16_t>(offset);
        return true;
    }

    void readField(Request& request, std::string_view key, std::string_view token) {
        if (key == "jsonrpc") version_ok_ = token == "\"2.0\"";
        else if (key == "method" && token.front() == '"') request.method = token.substr(1, token.size() - 2);
        else if (key == "id" && (token.front() == '"' || digit(token.front()) || token.front() == '-'))
            request.id = token;
        else if (key == "params") {
            params_ok_ = token.front() == '{';
            if (params_ok_) request.params = token;
        }
    }

    std::string_view text_;
    std::array<uint16_t, NusRequestParser::MaxOpenObjectKeys> keys_;
    size_t pos_ = 0;
    size_t key_count_ = 0;
    std::string_view* dataset_wordbook_;
    bool version_ok_ = false;
    bool params_ok_ = true;
};

} // namespace

void NusRequestParser::reset() {
    size_ = 0;
    request_ = {};
    ended_ = pending_cr_ = false;
}

NusRequestParser::Result NusRequestParser::feed(char byte) {
    if (ended_) reset();
    if (byte == '\n') {
        ended_ = true;
        return parse();
    }
    // A terminal CR belongs to CRLF and does not consume a body byte.
    if (pending_cr_) {
        if (size_ == line_.size()) return Result::TooLong;
        line_[size_++] = '\r';
    }
    pending_cr_ = byte == '\r';
    if (!pending_cr_) {
        if (size_ == line_.size()) return Result::TooLong;
        line_[size_++] = byte;
    }
    return Result::Waiting;
}

NusRequestParser::Result NusRequestParser::parseJson(std::string_view text, Request& request, std::string_view* dataset_wordbook) {
    request = {};
    if (dataset_wordbook) *dataset_wordbook = {};
    if (text.size() > MaxRequestBytes) return Result::TooLong;
    if (!validUtf8(text)) return Result::ParseError;
    return JsonRequestReader(text, dataset_wordbook).read(request);
}

NusRequestParser::Result NusRequestParser::parse() {
    auto text = std::string_view(line_.data(), size_);
    while (!text.empty() && blank(text.front())) text.remove_prefix(1);
    if (text.empty()) return Result::Empty;
    if (text.front() == '{') return parseJson(text, request_);
    if (!validUtf8(text)) return Result::ParseError;
    if (text.front() != '/') return Result::ParseError;

    text.remove_prefix(1);
    const auto end = text.find_first_of(" \t");
    const auto method = text.substr(0, end);
    if (method.empty()) return Result::InvalidRequest;
    for (char ch : method) {
        if (!lower(ch) && !digit(ch) && ch != '.' && ch != '_') return Result::InvalidRequest;
    }
    request_.method = method;
    request_.slash = true;
    if (end != std::string_view::npos && text.find_first_not_of(" \t", end) != std::string_view::npos)
        return Result::InvalidParams;
    return Result::Ready;
}

} // namespace geoputer::ble
