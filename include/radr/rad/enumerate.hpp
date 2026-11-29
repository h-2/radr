// -*- C++ -*-
//===----------------------------------------------------------------------===//
//
// Copyright (c) 2023-2026 Hannes Hauswedell
//
// Licensed under the Apache License v2.0 with LLVM Exceptions.
// See the LICENSE file for details.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#pragma once

#include "../version.hpp"

#if !RADR_FEATURE_ZIP
#    pragma GCC warning "This header requires C++23."
#else

#    include <iterator>
#    include <ranges>
#    include <tuple>
#    include <type_traits>
#    include <utility>

#    include "../class/borrowing_rad.hpp"
#    include "../concepts.hpp"
#    include "../detail/detail.hpp"
#    include "../detail/generic_iterator.hpp"
#    include "../detail/pipe.hpp"
#    include "../factory/iota.hpp"
#    include "../factory/zip.hpp"
#    include "../range_access.hpp"

namespace radr::detail
{

//!\brief Iterator of radr::enumerate: the underlying iterator and the index of the element.
template <std::forward_iterator UIt>
class enumerate_iterator : public generic_iterator_base<enumerate_iterator<UIt>, UIt>
{
    using base_t = generic_iterator_base<enumerate_iterator, UIt>;
    friend base_t;

    template <std::forward_iterator UIt2>
    friend class enumerate_iterator;

public:
    using value_type = std::tuple<std::iter_difference_t<UIt>, std::iter_value_t<UIt>>;
    using typename base_t::difference_type;

private:
    difference_type pos = 0;

public:
    enumerate_iterator() = default;

    constexpr enumerate_iterator(UIt u, difference_type p) : base_t{std::move(u)}, pos{p} {}

    template <different_from<UIt> UIt2>
        requires std::convertible_to<UIt2, UIt>
    constexpr enumerate_iterator(enumerate_iterator<UIt2> i) : base_t{std::move(i).base()}, pos{i.pos}
    {}

    /*!\brief The index; comparing it is cheaper than comparing the underlying iterator.
     * \private
     * \details Public, because GCC<=12 does not grant a befriended class's friendship to functions defined inside
     * that class.
     * \todo make private once GCC 12 is dropped.
     */
    constexpr difference_type compare_key() const noexcept { return pos; }

    constexpr auto operator*() const
    {
        return std::tuple<difference_type, std::iter_reference_t<UIt>>(pos, *this->base());
    }

    //!\brief Preserves the codegen of uit[n].
    constexpr auto operator[](difference_type n) const
        requires std::random_access_iterator<UIt>
    {
        return std::tuple<difference_type, std::iter_reference_t<UIt>>(pos + n, this->base()[n]);
    }

    using base_t::operator++;
    using base_t::operator--;

    constexpr enumerate_iterator & operator++()
    {
        ++pos;
        return base_t::operator++();
    }

    constexpr enumerate_iterator & operator--()
        requires std::bidirectional_iterator<UIt>
    {
        --pos;
        return base_t::operator--();
    }

    constexpr enumerate_iterator & operator+=(difference_type n)
        requires std::random_access_iterator<UIt>
    {
        pos += n;
        return base_t::operator+=(n);
    }

    constexpr enumerate_iterator & operator-=(difference_type n)
        requires std::random_access_iterator<UIt>
    {
        pos -= n;
        return base_t::operator-=(n);
    }

    friend constexpr auto iter_move(enumerate_iterator const & i) noexcept(
      noexcept(std::ranges::iter_move(i.base())) &&
      std::is_nothrow_move_constructible_v<std::iter_rvalue_reference_t<UIt>>)
    {
        return std::tuple<difference_type, std::iter_rvalue_reference_t<UIt>>(i.pos, std::ranges::iter_move(i.base()));
    }
};

inline constexpr auto enumerate_borrow = []<std::ranges::borrowed_range URange>(URange && urange)
    requires std::ranges::forward_range<URange>
{
    using diff_t = std::ranges::range_difference_t<URange>;

    auto const s = size_or_not(urange);

    auto beg  = enumerate_iterator<iterator_t<URange>>{radr::begin(urange), 0};
    auto cbeg = enumerate_iterator<const_iterator_t<URange>>{radr::cbegin(urange), 0};

    /* infinite */
    if constexpr (infinite_mp_range<URange>)
    {
        return borrowing_rad{beg, std::unreachable_sentinel, cbeg, std::unreachable_sentinel};
    }
    /* RA+sized */
    else if constexpr (std::ranges::random_access_range<URange> && std::ranges::sized_range<URange>)
    {
        auto end  = beg + static_cast<diff_t>(s);
        auto cend = cbeg + static_cast<diff_t>(s);

        return borrowing_rad{beg, end, cbeg, cend, s};
    }
    /* common; the index of the end is only known if sized */
    else if constexpr (common_range<URange> && std::ranges::sized_range<URange>)
    {
        auto end  = enumerate_iterator<iterator_t<URange>>{radr::end(urange), static_cast<diff_t>(s)};
        auto cend = enumerate_iterator<const_iterator_t<URange>>{radr::cend(urange), static_cast<diff_t>(s)};

        return borrowing_rad{beg, end, cbeg, cend, s};
    }
    /* all other cases; std::default_sentinel_t is preserved */
    else
    {
        constexpr auto make_sen = []<typename USen>(USen usen)
        {
            if constexpr (std::same_as<USen, std::default_sentinel_t>)
                return usen;
            else
                return generic_sentinel<USen>{std::move(usen)};
        };

        return borrowing_rad{beg, make_sen(radr::end(urange)), cbeg, make_sen(radr::cend(urange)), s};
    }
};

inline constexpr auto enumerate_coro = []<std::ranges::input_range URange>(URange && urange)
{
    static_assert(!container_lvalue<URange>, RADR_ASSERTSTRING_RVALUE);
    static_assert(std::movable<URange>, RADR_ASSERTSTRING_MOVABLE);

    using diff_t = std::ranges::range_difference_t<URange>;
    return radr::zip_sp(radr::iota_sp(diff_t{0}), std::move(urange));
};

} // namespace radr::detail

namespace radr
{

inline namespace cpo
{
/*!\brief Enumerate a range, yielding (index, value) pairs.
 * \param urange The underlying range.
 *
 * ### Multi-pass adaptor
 *
 * Requirements on \p urange :
 *   * radr::mp_range
 *
 * This adaptor preserves:
 *   * categories up to std::ranges::random_access_range
 *   * std::ranges::borrowed_range
 *   * std::ranges::sized_range
 *   * radr::common_range (but only if also sized)
 *   * radr::constant_range
 *   * radr::mutable_range (although the index element is always read-only)
 *
 * ### Single-pass adaptor
 *
 * Requirements on \p urange :
 *   * std::ranges::input_range
 *
 * Returns a radr::generator of `std::tuple<range_difference_t, std::ranges::ranges_reference_t<URange>>`.
 */
inline constexpr auto enumerate = detail::pipe_without_args_fn{detail::enumerate_coro, detail::enumerate_borrow};
} // namespace cpo
} // namespace radr

#endif
