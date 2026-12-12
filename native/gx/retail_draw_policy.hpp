// SPDX-License-Identifier: MIT
#pragma once
// Which renderer may draw a retail material. Pure decisions shared by the
// pipeline-cache owner (retail_fallback_pipeline.inc) and the draw site
// (aurora_retail.py), tested without a device (tests/test_retail_draw_policy.cpp).
namespace gcnllr::retail {
// Invalid: an enum or index no renderer can use. GeneralOnly: valid GX that
// the specialized builder aborts on. Specialized: the specialized builder can
// create it (the general path may still draw it while it compiles).
enum class RecipeSupport { Invalid, GeneralOnly, Specialized };

// Whether a specialized pipeline may be requested (queued or built). Never for
// GeneralOnly: its builder would abort the process. Invalid materials keep
// the request; no other path can draw them either.
constexpr bool may_request_specialized(RecipeSupport support) noexcept {
    return support != RecipeSupport::GeneralOnly;
}

enum class RefRequest { None, Queue, Block };
// What retail_pipeline_ref asks the pipeline cache for: nothing (an empty ref)
// for GeneralOnly, an asynchronous compile when the general path can stand in,
// otherwise the blocking first-draw build.
constexpr RefRequest ref_request(RecipeSupport support, bool fallback) noexcept {
    return !may_request_specialized(support) ? RefRequest::None : fallback ? RefRequest::Queue : RefRequest::Block;
}

enum class DrawRoute { General, Specialized, Skip };
// The route once the general path has drawn, refused or not been tried. A
// material without a specialized pipeline that the general path did not draw
// is skipped: the only draw the retail renderer skips on purpose.
constexpr DrawRoute draw_route(bool general_drawn, bool specialized) noexcept {
    return general_drawn ? DrawRoute::General : specialized ? DrawRoute::Specialized : DrawRoute::Skip;
}
}
