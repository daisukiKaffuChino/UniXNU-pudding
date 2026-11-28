# PuddingWatchdog

This built-in IOKit service is a userspace compatibility candidate, not a
hardware watchdog or PMU implementation. The personality attaches
`PuddingWatchdog` to `IOResources` under `IOMatchCategory=IOWatchdog`. That
category does not make it discoverable via `IOServiceMatching("IOWatchdog")`:
that lookup uses the `IOProviderClass` metaclass. The current patch does not
alias or replace the Apple class. Stock watchdogd discovery and authorization
are not verified; this is not a device-boot candidate.

Connection type 1 and the administrator privilege are required. Selectors
0 through 9 are checked against the recovered argument-count and structure-size
table: selector 2 takes a 0x800-byte structure, selector 7 takes one scalar,
and selector 9 returns two structure bytes. Valid known selectors return
success with any outputs zeroed; selector 0's scalar zero reports monitoring
disabled. Unknown selectors and malformed arguments are rejected. The service
publishes integer `IOPMUPrimary=1`. `setProperties` always returns success and
copies an `IOPMUBootStage` OSNumber into the in-memory IORegistry when supplied.
No hardware register, interrupt, PMU, reset path, or persistent storage is
accessed; successful stub calls do not mean watchdog monitoring is active.

`scripts/stage-pudding-watchdog.py` stages this source into the selected XNU
tree as part of the board archive steps. Verification must include the
actual ARM64/iOS 17 object, linked service/personality, watchdogd selector-0
and PMU matching contracts, and an unchanged panic/exit policy.
