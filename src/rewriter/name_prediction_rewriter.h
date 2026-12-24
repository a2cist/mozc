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
    const auto matches = FindNames(std::string_view(key.data(), key.size()));
    if (matches.begin() == matches.end()) return false;
    using A = converter::Attribute;
    const auto size = segment->candidates_size();
    const size_t pos = std::min<size_t>(2, size);
    for (size_t i = 0; i < size; ++i) {
      const auto& c = segment->candidate(i);
      if (i >= pos && (c.attributes & (A::USER_DICTIONARY |
          A::USER_HISTORY_PREDICTION | A::RERANKED | A::NO_MODIFICATION)))
        return false;
    }
    size_t inserted = 0;
    size_t considered = 0;
    for (const auto& entry : matches) {
      if (++considered > 2) break;
      bool duplicate = false;
      for (size_t i = 0; i < segment->candidates_size(); ++i) {
        if (segment->candidate(i).value == entry.value) {
          duplicate = true;
          break;
        }
      }
      if (duplicate) continue;
      const size_t index = pos + inserted;
      if (request.request_type() == ConversionRequest::SUGGESTION &&
          index >= request.config().suggestions_size()) break;
      auto* c = segment->insert_candidate(static_cast<int>(index));
      c->key = std::string(entry.reading);
      c->content_key = c->key;
      c->value = std::string(entry.value);
      c->content_value = c->value;
      c->description = "人名";
      if (++inserted == 2) break;
    }
    return inserted != 0;
  }
};
}  // namespace mozc::experimental
#endif
