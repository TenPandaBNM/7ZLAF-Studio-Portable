# Project licence compatibility matrix

Assessment date: 2026-12-03. The columns refer to the **present proposed full distribution**, not merely whether an owner may license independently authored files. They are release-gate assessments, not definitive legal opinions. All rows are restricted because the tracked Linux FFmpeg build contains `--enable-nonfree` alongside GPL and FDK AAC, and other exact-artifact rights are unresolved. Thus none is presently certified allowed. The project may separately own and license its code under a different compatible licence, but may not use that label to override third-party terms.

| Licence | Allowed | Restricted | Prohibited | Reason |
|---|---|---|---|---|
| MIT | No clearance | Yes | Not categorically for standalone first-party code | MIT code may be GPL-compatible, but a Mutagen-linked combined release must satisfy GPL terms on the conservative view. Nonfree FFmpeg and missing evidence separately block the present Linux release. |
| BSD-2-Clause | No clearance | Yes | Not categorically for standalone first-party code | Same combined-work and distribution conditions; preserve required notices. |
| BSD-3-Clause | No clearance | Yes | Not categorically for standalone first-party code | Same, plus non-endorsement condition. |
| Apache-2.0 | No clearance | Yes | Not categorically for standalone first-party code | GPL-3 can accommodate Apache-2.0; Apache-2.0 is incompatible with GPL-2.0-only combinations. Confirm all exact terms; Mutagen permits GPL-3. The current Linux binary remains blocked. |
| MPL-2.0 | No clearance | Yes | Not categorically | Check secondary-licence eligibility and exact file-level conditions for combined GPL distribution; cannot assume compatibility of every MPL-covered file. |
| LGPL-3.0 | No clearance | Yes | Not categorically | GPL-3 combined distribution may be possible subject to LGPL/GPL terms; LGPL-only terms cannot replace Mutagen's GPL obligations. Recheck all components. |
| GPL-3.0 | No clearance | Yes | Not categorically | Best candidate for Mutagen GPL-2-or-later and Qt LGPL-3 under stated assumptions; cannot override nonfree FFmpeg, unrelated restrictive rights, missing source, licences, or ownership. |
| Proprietary commercial | No clearance | Yes | Proprietary-only distribution of a GPL-covered combined work without separate permission is not recommended | Sales are allowed by GPL, but source and recipient freedoms are required for covered combinations. Replace Mutagen or obtain separate rights, address Qt LGPL/commercial terms and all other component obligations. Nonfree FFmpeg is an independent blocker. |

The local Windows build also contains Qt Virtual Keyboard, which upstream offers under GPL-3.0 or commercial terms. Check its actual release presence, licence election and combined-work relationship separately; removing Mutagen alone is not sufficient.

**After remediation:** the most permissive licence for independent project code could be MIT or BSD-2-Clause, but the distributed combined work may still require GPL compliance. MIT is simple for contributors, while GPL-3.0-or-later is the more coherent community/open-source candidate for the existing combination. For a closed-source commercial product, a proprietary licence is a business option only after dependency replacement or appropriate separate permissions and an artifact-by-artifact review. GPL licensing also permits commercial sale; it does not permit denying GPL freedoms to recipients of covered works.

**Legal assumption:** application/Mutagen integration is treated conservatively as a single covered combined work. Separate executables may be separate works; that does not remove obligations for the executables themselves. No row constitutes authority to distribute an unchanged current artifact. See `LICENSE_REVIEW.md` and `MISSING_LICENSE_WARNINGS.md`.
