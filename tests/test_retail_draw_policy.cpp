// SPDX-License-Identifier: MIT
#undef NDEBUG
#include "../native/gx/retail_draw_policy.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace gcnllr::retail;

// A material the specialized builder aborts on is never requested from it,
// whether or not the general path can stand in.
static_assert(!may_request_specialized(RecipeSupport::GeneralOnly));
static_assert(ref_request(RecipeSupport::GeneralOnly, true) == RefRequest::None);
static_assert(ref_request(RecipeSupport::GeneralOnly, false) == RefRequest::None);
// Specialized materials queue behind a ready general path, else block.
static_assert(ref_request(RecipeSupport::Specialized, true) == RefRequest::Queue);
static_assert(ref_request(RecipeSupport::Specialized, false) == RefRequest::Block);
// Invalid materials keep today's request: no other path can draw them.
static_assert(ref_request(RecipeSupport::Invalid, true) == RefRequest::Queue);
static_assert(ref_request(RecipeSupport::Invalid, false) == RefRequest::Block);

int main() {
    // The draw site's route after the general path drew, refused or was not tried.
    for (const auto support : {RecipeSupport::Invalid, RecipeSupport::GeneralOnly, RecipeSupport::Specialized}) {
        const bool specialized = may_request_specialized(support);
        assert(draw_route(true, specialized) == DrawRoute::General);
        const auto refused = draw_route(false, specialized);
        // Only a GeneralOnly material the general path did not draw is skipped.
        assert((refused == DrawRoute::Skip) == (support == RecipeSupport::GeneralOnly));
        if (support != RecipeSupport::GeneralOnly) assert(refused == DrawRoute::Specialized);
    }
    std::puts("retail draw policy: ok");
    return 0;
}
