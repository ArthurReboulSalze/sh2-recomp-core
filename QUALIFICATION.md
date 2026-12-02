# Historical component qualification

The archived mstan/sh2-recomp-core-candidate-20261124 snapshot
d8c745312de962b787c38be258bd220469d7cf75 recorded a standalone Windows native build
and 9 passing CTest cases against dedicated-core baseline
d73b0c408e563cc9f91c209de29d1c77b3a73d09.

This preserves the extraction qualification record. It qualifies the component
contracts at that snapshot; it does not establish current system integration,
gameplay, audio quality or a performance improvement. Later changes require
their own validation.

The extraction also consolidated owner-authored architecture changes from
mstan/saturnllr branch deps/sh2-recomp-core at
aa7a33759b7ca44e1a272832f13a8f1d2f2a0927. Consumer pins were unchanged.
