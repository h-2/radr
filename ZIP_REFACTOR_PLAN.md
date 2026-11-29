# Plan: CRTP refactoring of `zip_iterator`

**Status:** enumerate has already been moved out of the zip machinery onto `generic_iterator_base` (see
`ENUMERATE_REFACTOR_PLAN.md`). `zip_iterator_kind::enumerate` and `enumerate_sentinel` no longer exist. The hook design
of `generic_iterator_base` that came out of that work (§3) is the template for `zip_iterator_base`.

## 1. What the current design actually encodes

`zip_iterator<kind, ZipPolicy, UIt...>` mixes two independent axes.

**The `ZipPolicy` axis (how dereferencing works).** It controls `value_type`, `operator*`, `iter_move` (element-wise, or the fallback) and whether `iter_swap` exists.

**The `zip_iterator_kind` axis (how the iterator behaves).** It controls:

| kind | rebind | compare key | `++`/`--` | sentinel |
|---|---|---|---|---|
| `container` | none (the generic distance-based rebind handles it) | all elements | lockstep | `zip_sentinel` |
| `adaptor` | element 0 | all elements | lockstep | `zip_sentinel` |
| `adjacent` | rebind element 0, re-derive the rest | first if bidi, else last | shift + one increment if not RA | `adjacent_sentinel` (compares `back()`) |

The combinations actually used are container×{tuple, transform}, adaptor×{tuple, transform} and adjacent×{tuple, transform}.

## 2. Target hierarchy

| class | file | replaces |
|---|---|---|
| `zip_iterator_base<D, UIt...>` | new `detail/zip_iterator.hpp` | the shared part of `zip_iterator` |
| `zip_iterator<UIt...>` | `detail/zip_iterator.hpp` | adaptor/container × tuple |
| `zip_transform_iterator<Fn, UIt...>` | `detail/zip_iterator.hpp` | adaptor/container × transform |
| `adjacent_iterator_base<D, UIt, N>` (intermediate CRTP layer) | `detail/adjacent_iterator.hpp` | everything `kind == adjacent` does |
| `adjacent_iterator<UIt, N>` | `rad/adjacent.hpp`, next to `adjacent_ra_iterator` | adjacent × tuple |
| `adjacent_transform_iterator<UIt, N, Fn>` | `rad/adjacent_transform.hpp`, next to `adjacent_transform_ra_iterator` | adjacent × transform |

This mirrors commit `0644579`: the tuple and transform variants become sibling classes, the same way `adjacent_ra_iterator` and `adjacent_transform_ra_iterator` are.

**Key insight: the `container` kind can go away entirely.** Its only difference from `adaptor` is that it has no `tag_invoke` for rebind, so that the `iterator_t<Container>` overload in `custom/rebind_iterator.hpp` takes over. The derived rebind friend can be constrained with `requires (!is_iterator_of<D, Container>)` instead. A zip iterator is only ever rebound against its own `zip_container` (it is always at the source of a pipe), so the generic overload wins exactly when it should. This needs an explicit test: deep-copy `owning_rad<zip_container> | take(n)` and an owning `zip_container | zip_with(std::ref(x))`.

## 3. `zip_iterator_base<D, UIt...>`

The base owns everything that does not depend on the axes above:
- **Storage:** `std::array` if all `UIt` are the same type, otherwise `std::tuple`.
- **Accessor:** `base_storage()`. Keep this name rather than `base()`, because a `base()` would make the rebind fallback viable, as the existing comment explains.
- **Associated types:** `iterator_concept` and `difference_type`.
- **Construction:** `move_assign_elements` and a protected converting constructor from another base's storage. This bridges tuple↔array for iterator→const_iterator conversion (`zip_with_transform_mp.mixed_constness`).
- **Navigation:** `++ -- += -= []`, all comparisons, `+`, `-` and the iterator difference.
- **Rebind helper:** a protected static `rebind_at<I>(it, old, new)` that the derived friends use.

The hooks follow `generic_iterator_base` exactly, so that both bases behave the same:
1. **`compare_key()`**: default `current` (the whole storage). Adjacent hides it (first iterator if bidi, else `back()`). The base's comparison friends call `x.compare_key()` on `D const &`, so name hiding picks the derived version.
   - Public, documented with `\private` and `\todo make private once GCC 12 is dropped.` It is public only because GCC≤12 does not grant a befriended class's friendship to functions defined inside that class; by the standard, `friend base_t;` in the derived class suffices.
   - Every derived class declares `friend base_t;` (typical for CRTP and needed once the hook becomes private).
2. **Iterator difference:** if the key is subtractable and `std::disable_sized_sentinel_for` is not set for it (the `is_subtractable` member of `generic_iterator_base`), the difference of the keys is used; otherwise the minimum over all elements, which requires `std::sized_sentinel_for` for every `UIt`.
   - The default key (the whole storage) is not subtractable, so `zip_iterator` keeps the minimum.
   - Adjacent's key is a single `UIt`, so it automatically gets the cheaper one-element difference (previously listed as an optional improvement).
   - `is_subtractable` could move to a shared helper used by both bases.
3. **Prefix `++`/`--`**: `adjacent_iterator_base` overrides them with `using base_t::operator++;` plus its own prefix version. The base's postfix operators call `++derived()`/`--derived()`, as in `generic_iterator_base`.

**The base declares no `iter_move`, `iter_swap` or rebind `tag_invoke`.** Hidden friends with the same signature in base and derived are redefinitions; `generic_iterator_base`'s documentation already notes this. Every derived class therefore writes its own rebind friend (a one-liner using `rebind_at`).

## 4. Derived classes

- **`zip_iterator`:**
  - `value_type = tuple<iter_value_t<UIt>...>`.
  - `operator*`, element-wise `iter_move`/`iter_swap`.
  - Rebind element 0, constrained as described in §2.
- **`zip_transform_iterator`:**
  - `semiregular_box<Fn>` and `func()`.
  - `operator*` invokes `Fn`.
  - The `iter_move` fallback and no `iter_swap`, as today.
  - An `operator[]` override that avoids copying `fn`, matching `transform_iterator`.
- **`adjacent_iterator_base`** inherits `zip_iterator_base<D, UIt×N>`:
  - The shifting `++`/`--`.
  - `compare_key()` (first if bidi, else `back()`).
  - The re-deriving rebind, as a protected static helper, because of the friend redefinition issue.
  - It is also the deduction target for `adjacent_sentinel`.
- **`adjacent_iterator` / `adjacent_transform_iterator`:** only the dereference part, like the RA versions.

## 5. Sentinels

- **`zip_sentinel<tuple<UIt...>, tuple<USen...>>`:** its friends deduce against `zip_iterator_base<D, UIt...>`, the same trick `generic_sentinel` uses. The deduction guide does the same, since CTAD deduces through derived-to-base too.
- **`adjacent_sentinel`:** deduces against `adjacent_iterator_base<D, UIt, N>`. Its current pattern `zip_iterator<adjacent, Deref, Its...>` plus `same_as<UIt, Its>...` gets simpler.
- Sentinel comparisons and differences keep using `base_storage()`, never `compare_key()`.

## 6. Borrow functions

Following the `make_it` pattern from commit `0644579`:
- `zip_with_borrow_impl<k>(policy, rngs...)` becomes `zip_with_borrow_impl(make_it, rngs...)`, where `make_it` takes the underlying iterators.
- `adjacent_borrow_impl_regular<N>(deref, urange)` becomes `adjacent_borrow_impl_regular<N>(urange, make_it)`, where `make_it` takes a `std::array<UIt, N>`. This matches `adjacent_borrow_ra`.
- `make_zip_it`, `make_zip_it_with` and the `make_adj_it(deref, …)` overloads go away (`make_adj_it_array` stays). So does the probably unused `zip_iterator(UIt...)` deduction guide. `make_zip_it` is already unused since enumerate moved.

Some helpers that depend on the policies need replacing:
- `adjacent_window_value<Policy, …>` uses `Policy::value_type`. I'd add one helper that instantiates a template with N copies of `UIt` (`pack_helper` already exists). It would serve the adjacent value types, the RA iterators and the `zip_iterator_base<D, UIt×N>` base of `adjacent_iterator_base`.
- `zip_policy_transform_constraints_n` stays a variable template, because concepts can't be template template arguments.
- `adjacent_tuple_fn` should move next to `zip_iterator` if folding (§9, question 2) is wanted.

## 7. `zip_container` (public API)

`zip_container<ZipPolicy, URanges...>` exposes the policy, and `radr::zip_policy_tuple`, `radr::zip_policy_transform` and `radr::zip_policy_transform_constraints` all live in `radr::`. My proposal:
- Use `zip_container<Fn, URanges...>` with `Fn = void` meaning a tuple.
- Store `semiregular_box<Fn>` or `empty_t` through `[[no_unique_address]]`.
- Pick `iterator` with `conditional_t<is_void_v<Fn>, zip_iterator<…>, zip_transform_iterator<Fn, …>>`.
- Adapt the CTAD guides.
- Move or rename the concept into `detail`.

Tests that pattern-match on the policy need updating: `factory/zip.cpp:56` and `factory/zip_transform.cpp:50`. Nothing in `docs/` mentions these types.

## 8. Challenges and risks

- **Rebind overload resolution.** The `!is_iterator_of` approach from §2 is the most delicate part. If it turns out ambiguous with the `iterator_t<Container>` and `base()` fallback overloads, the fallback is a `bool` template parameter on `zip_iterator` and `zip_transform_iterator`.
- **Compiler bugs:**
  - GCC≤12 friendship: sentinels must keep using `base_storage()`, and `compare_key()` stays public.
  - clang 17 and 19 crash on lambdas inside `static_assert`: keep the variable-template helpers.
  - Test GCC 12/13 and clang 17/19 with both `-std=c++20` and `-std=c++23`.
- **C++20 vs C++23.** `zip_iterator` (tuple) lives in a header that must still compile in C++20, but only `zip_container<void, …>` instantiates it. `zip_transform_iterator` and `adjacent_transform_iterator` must not depend on anything tuple-related. `adjacent_iterator` should sit outside the `RADR_FEATURE_ZIP` guard, like `adjacent_ra_iterator`.
- **Iterator sizes.** `integration/iterator_size.cpp` must keep passing. Moving `fn` behind the storage only changes padding.
- **Codegen.**
  - Keep the "compare first" choice for adjacent.
  - Keep "no shifting for RA", because shifting prevents vectorisation.
- **More class templates.** One becomes six. Duplication between the tuple and transform siblings (`iter_move`/`iter_swap` bodies, the `Fn` holder) should go into small free helpers rather than a further layer.

## 9. Decisions

Settled:
- **Hook style:** a public `compare_key()` hidden in derived classes, as in `generic_iterator_base` (§3).
- **Enumerate:** on `generic_iterator_base`, done.

Open:
1. **`zip_container` signature:** `zip_container<Fn /*void = tuple*/, URanges...>`, or something else, such as a separate transform container? Can `radr::zip_policy_*` be removed outright?
2. **Transform folding:** in scope or not? `zip_iterator` and `adjacent_iterator` could get `fold()`, so that `zip | transform` collapses into `zip_transform_iterator`. That only pays off if `transform_borrow`'s sentinel condition is generalised to "the sentinel is a `sentinel_for` the folded iterator". That condition needs checking against stateful sentinels like `take_while`'s. I'd keep it as a follow-up.

## 10. Order of work

1. Add `zip_iterator_base`, `zip_iterator`, `zip_transform_iterator` and `zip_sentinel`. Port `zip_container`, zip, zip_with and the transform variants, plus the factories.
2. Add `adjacent_iterator_base` and its two siblings. Port `adjacent_borrow_impl_regular`, adjacent, adjacent_transform and pairwise.
3. Remove `zip_iterator_kind`, the policies and the leftover helpers.
4. Update the tests and add the rebind tests from §2.
5. Build and test with both standards and several compilers, check iterator sizes, run clang-format17, and update `implementation_status.md` if needed.
