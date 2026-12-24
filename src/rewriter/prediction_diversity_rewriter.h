#ifndef MOZC_REWRITER_PREDICTION_DIVERSITY_REWRITER_H_
#define MOZC_REWRITER_PREDICTION_DIVERSITY_REWRITER_H_

#include <algorithm>
#include <cstddef>
#include <string_view>

#include "converter/attribute.h"
#include "converter/segments.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "rewriter/prediction_diversity.h"
#include "rewriter/rewriter_interface.h"

namespace mozc::experimental {
class PredictionDiversityRewriter final : public RewriterInterface {
 public:
  int capability(const ConversionRequest&) const override {
    return PREDICTION | SUGGESTION;
  }

  bool Rewrite(const ConversionRequest& request, Segments* segments) const override {
    const auto type = request.request_type();
    if (!request.config().custom_prediction_diversity() ||
        !request.config().use_dictionary_suggest() ||
        (type != ConversionRequest::PREDICTION && type != ConversionRequest::SUGGESTION) ||
        request.incognito_mode() || request.request().mixed_conversion() ||
        request.context().input_field_type() != commands::Context::NORMAL ||
        segments->conversion_segments_size() != 1) return false;
    auto* segment = segments->mutable_conversion_segment(0);
    if (segment->segment_type() != Segment::FREE || segment->key() != request.key() ||
        segment->candidates_size() < 4 || segment->key().empty()) return false;
    using A = converter::Attribute;
    constexpr auto protect = A::RERANKED | A::USER_DICTIONARY |
        A::USER_SEGMENT_HISTORY_REWRITER | A::USER_HISTORY_PREDICTION |
        A::WEAK_USER_HISTORY_PREDICTION | A::NO_MODIFICATION |
        A::PARTIALLY_KEY_CONSUMED | A::COMMAND_CANDIDATE | A::NO_LEARNING |
        A::TYPING_CORRECTION | A::READING_CORRECTION | A::TYPING_COMPLETION;
    diversity::Window rows{};
    const auto count = std::min<size_t>(segment->candidates_size(), rows.size());
    for (size_t i = 0; i < count; ++i) {
      const auto& c = segment->candidate(i);
      rows[i] = {c.key, c.value, (c.attributes & protect) != 0 ||
                 c.effective_converted_segment_count() != 1};
    }
    const size_t visible = type == ConversionRequest::SUGGESTION
                               ? request.config().suggestions_size() : 5;
    const auto key = segment->key();
    return diversity::Diversify(rows, count, visible,
        std::string_view(key.data(), key.size()), [segment](size_t from, size_t to) {
          segment->move_candidate(static_cast<int>(from), static_cast<int>(to));
        });
  }
};
}  // namespace mozc::experimental
#endif
