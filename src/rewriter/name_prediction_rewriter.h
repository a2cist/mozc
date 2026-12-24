#ifndef MOZC_REWRITER_NAME_PREDICTION_REWRITER_H_
#define MOZC_REWRITER_NAME_PREDICTION_REWRITER_H_

#include <algorithm>
#include <string>
#include <string_view>

#include "converter/attribute.h"
#include "converter/segments.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "rewriter/name_index.h"
#include "rewriter/rewriter_interface.h"

namespace mozc::experimental {
class NamePredictionRewriter final : public RewriterInterface {
 public:
  int capability(const ConversionRequest&) const override {
    return PREDICTION | SUGGESTION;
  }

  bool Rewrite(const ConversionRequest& request, Segments* segments) const override {
    if (!request.config().custom_name_prediction() ||
        !request.config().use_dictionary_suggest() ||
        request.request().mixed_conversion() || request.incognito_mode() ||
        request.context().input_field_type() != commands::Context::NORMAL ||
        (request.request_type() != ConversionRequest::PREDICTION &&
         request.request_type() != ConversionRequest::SUGGESTION) ||
        segments->conversion_segments_size() != 1) return false;
    auto* segment = segments->mutable_conversion_segment(0);
    if (segment->segment_type() != Segment::FREE ||
        segment->key() != request.key()) return false;
    const auto key = segment->key();
    const auto* entry = FindName(std::string_view(key.data(), key.size()));
    if (!entry) return false;
    using A = converter::Attribute;
    const auto size = segment->candidates_size();
    const size_t pos = std::min<size_t>(2, size);
    for (size_t i = 0; i < size; ++i) {
      const auto& c = segment->candidate(i);
      if (c.value == entry->value) return false;
      if (i >= pos && (c.attributes & (A::USER_DICTIONARY |
          A::USER_HISTORY_PREDICTION | A::RERANKED | A::NO_MODIFICATION)))
        return false;
    }
    auto* c = segment->insert_candidate(static_cast<int>(pos));
    c->key = std::string(entry->reading);
    c->content_key = c->key;
    c->value = std::string(entry->value);
    c->content_value = c->value;
    c->description = "人名";
    return true;
  }
};
}  // namespace mozc::experimental
#endif
