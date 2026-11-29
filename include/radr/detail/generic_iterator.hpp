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

#include <concepts>
#include <iterator>
#include <type_traits>
#include <utility>

#include "../class/borrowing_rad.hpp"
#include "../concepts.hpp"
#include "../custom/tags.hpp"
#include "../range_access.hpp"
#include "detail.hpp"

namespace radr::detail
{

/*!\brief CRTP base of iterators that adapt a single underlying iterator.
 * \tparam D   The derived iterator.
 * \tparam UIt The underlying iterator.
 * \details
 *
 * Provides navigation, comparison, rebind and the comparisons with std::default_sentinel_t; all operate on the
 * underlying iterator.
 *
 * The derived iterator must provide `operator*` and `value_type`. It may hide `operator[]` (default: `*(d + n)`) and
 * may add hidden-friend `iter_move`/`iter_swap` (default: the fallbacks of std::ranges). A hidden friend with the same
 * signature in both classes would be a redefinition; hence the base declares neither.
 *
 * The derived iterator may also
 *   * hide `compare_key()`, the key for comparisons between two iterators (default: `base()`); it needs to support
 *     the same comparisons as `UIt`. If keys can be subtracted (and std::disable_sized_sentinel_for is not set for
 *     them), their difference must be the distance of the iterators; it then provides the difference of two
 *     iterators, even if `UIt` does not model std::sized_sentinel_for itself.
 *   * override the prefix `operator++`/`operator--` and `operator+=`/`operator-=` to advance additional state; the
 *     postfix operators then need to be re-introduced via `using`.
 *
 * A derived iterator that provides `fold(fn2)` is folded into by radr::transform (see transform.hpp).
 */
template <typename D, std::forward_iterator UIt>
class generic_iterator_base
{
    [[no_unique_address]] UIt uit{};

    constexpr D &       derived() noexcept { return static_cast<D &>(*this); }
    constexpr D const & derived() const noexcept { return static_cast<D const &>(*this); }

    template <typename Container>
    constexpr friend D tag_invoke(custom::rebind_iterator_tag,
                                  D           it,
                                  Container & container_old,
                                  Container & container_new)
    {
        auto & u = static_cast<generic_iterator_base &>(it).uit;
        u        = tag_invoke(custom::rebind_iterator_tag{}, u, container_old, container_new);
        return it;
    }

    //!\brief Whether the keys of two iterators can be subtracted; for the default key, like std::sized_sentinel_for.
    template <typename D2 = D, typename K = std::remove_cvref_t<decltype(std::declval<D2 const &>().compare_key())>>
    static constexpr bool is_subtractable = !std::disable_sized_sentinel_for<K, K> && requires(K const & k) {
        {
            k - k
        } -> std::convertible_to<std::iter_difference_t<UIt>>;
    };

protected:
    generic_iterator_base() = default;

    constexpr explicit generic_iterator_base(UIt u) : uit{std::move(u)} {}

public:
    using iterator_concept =
      std::conditional_t<std::contiguous_iterator<UIt>, std::random_access_iterator_tag, iterator_tag_t<UIt>>;
    using difference_type = std::iter_difference_t<UIt>;

    constexpr UIt const & base() const & noexcept { return uit; }
    constexpr UIt         base() && { return std::move(uit); }

    /*!\brief The key for comparisons between two iterators.
     * \private
     * \details Public, because GCC<=12 does not grant a befriended class's friendship to functions defined inside
     * that class.
     * \todo make private once GCC 12 is dropped.
     */
    constexpr UIt const & compare_key() const noexcept { return uit; }

    constexpr decltype(auto) operator[](difference_type n) const
        requires std::random_access_iterator<UIt>
    {
        return *(derived() + n);
    }

    constexpr D & operator++()
    {
        ++uit;
        return derived();
    }

    constexpr D operator++(int)
    {
        D tmp = derived();
        ++derived();
        return tmp;
    }

    constexpr D & operator--()
        requires std::bidirectional_iterator<UIt>
    {
        --uit;
        return derived();
    }

    constexpr D operator--(int)
        requires std::bidirectional_iterator<UIt>
    {
        D tmp = derived();
        --derived();
        return tmp;
    }

    constexpr D & operator+=(difference_type n)
        requires std::random_access_iterator<UIt>
    {
        uit += n;
        return derived();
    }

    constexpr D & operator-=(difference_type n)
        requires std::random_access_iterator<UIt>
    {
        uit -= n;
        return derived();
    }

    friend constexpr bool operator==(D const & x, D const & y) { return x.compare_key() == y.compare_key(); }

    friend constexpr bool operator<(D const & x, D const & y)
        requires std::random_access_iterator<UIt>
    {
        return x.compare_key() < y.compare_key();
    }

    friend constexpr bool operator>(D const & x, D const & y)
        requires std::random_access_iterator<UIt>
    {
        return x.compare_key() > y.compare_key();
    }

    friend constexpr bool operator<=(D const & x, D const & y)
        requires std::random_access_iterator<UIt>
    {
        return x.compare_key() <= y.compare_key();
    }

    friend constexpr bool operator>=(D const & x, D const & y)
        requires std::random_access_iterator<UIt>
    {
        return x.compare_key() >= y.compare_key();
    }

    friend constexpr auto operator<=>(D const & x, D const & y)
        requires std::random_access_iterator<UIt> && std::three_way_comparable<UIt>
    {
        return x.compare_key() <=> y.compare_key();
    }

    friend constexpr D operator+(D i, difference_type n)
        requires std::random_access_iterator<UIt>
    {
        return i += n;
    }

    friend constexpr D operator+(difference_type n, D i)
        requires std::random_access_iterator<UIt>
    {
        return i += n;
    }

    friend constexpr D operator-(D i, difference_type n)
        requires std::random_access_iterator<UIt>
    {
        return i -= n;
    }

    friend constexpr difference_type operator-(D const & x, D const & y)
        requires is_subtractable<>
    {
        return x.compare_key() - y.compare_key();
    }

    /* std::default_sentinel_t is preserved as sentinel (instead of being wrapped in generic_sentinel) */
    friend constexpr bool operator==(D const & x, std::default_sentinel_t)
        requires std::sentinel_for<std::default_sentinel_t, UIt>
    {
        return x.base() == std::default_sentinel;
    }

    friend constexpr difference_type operator-(D const & x, std::default_sentinel_t)
        requires std::sized_sentinel_for<std::default_sentinel_t, UIt>
    {
        return x.base() - std::default_sentinel;
    }

    friend constexpr difference_type operator-(std::default_sentinel_t, D const & y)
        requires std::sized_sentinel_for<std::default_sentinel_t, UIt>
    {
        return std::default_sentinel - y.base();
    }
};

//!\brief Sentinel for every radr::detail::generic_iterator_base; independent of the derived iterator.
template <typename USen>
class generic_sentinel
{
    [[no_unique_address]] USen end_{};

    template <typename USen2>
    friend class generic_sentinel;

public:
    generic_sentinel() = default;

    constexpr explicit generic_sentinel(USen end) : end_{std::move(end)} {}

    template <different_from<USen> USen2>
        requires std::convertible_to<USen2, USen>
    constexpr generic_sentinel(generic_sentinel<USen2> s) : end_{std::move(s.end_)}
    {}

    constexpr USen base() const { return end_; }

    /* deduced against the base class: matches every derived iterator */
    template <typename D, typename UIt>
        requires std::sentinel_for<USen, UIt>
    friend constexpr bool operator==(generic_iterator_base<D, UIt> const & x, generic_sentinel const & y)
    {
        return x.base() == y.end_;
    }

    template <typename D, typename UIt>
        requires std::sized_sentinel_for<USen, UIt>
    friend constexpr std::iter_difference_t<UIt> operator-(generic_iterator_base<D, UIt> const & x,
                                                           generic_sentinel const &              y)
    {
        return x.base() - y.end_;
    }

    template <typename D, typename UIt>
        requires std::sized_sentinel_for<USen, UIt>
    friend constexpr std::iter_difference_t<UIt> operator-(generic_sentinel const &              x,
                                                           generic_iterator_base<D, UIt> const & y)
    {
        return x.end_ - y.base();
    }
};

template <typename T>
inline constexpr bool is_generic_sentinel = false;

template <typename USen>
inline constexpr bool is_generic_sentinel<generic_sentinel<USen>> = true;

//!\brief Wraps an underlying iterator-sentinel pair; \p make_it creates the derived iterator. Stateless sentinels are preserved.
inline constexpr auto make_generic_iterator_sentinel_pair =
  []<typename UIt, typename USen>(UIt uit, USen usen, auto const & make_it)
{
    if constexpr (std::same_as<UIt, USen>)
        return std::pair{make_it(std::move(uit)), make_it(std::move(usen))};
    else if constexpr (one_of<USen, std::unreachable_sentinel_t, std::default_sentinel_t>)
        return std::pair{make_it(std::move(uit)), usen};
    else
        return std::pair{make_it(std::move(uit)), generic_sentinel<USen>{std::move(usen)}};
};

//!\brief Borrows \p urange with every iterator wrapped by \p make_it.
inline constexpr auto generic_borrow = []<typename URange>(URange && urange, auto const & make_it)
{
    auto [beg, end]   = make_generic_iterator_sentinel_pair(radr::begin(urange), radr::end(urange), make_it);
    auto [cbeg, cend] = make_generic_iterator_sentinel_pair(radr::cbegin(urange), radr::cend(urange), make_it);

    return borrowing_rad{beg, end, cbeg, cend, detail::size_or_not(urange)};
};

} // namespace radr::detail
