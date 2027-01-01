# Audiate session for Phase 9

Record dry, in mono, with no music, chimes or radio filters. Keep the same speaker, gain, distance and speaking rate for a whole bank. Use the existing acknowledged.wav and calling inbound.wav for cadence before casting each returning voice. No identity match to an Audiate preset is implied. Record new WAVs outside the original numbered folders. Preserve the legacy masters.

## Session order

1. Use Radio-01 through Radio-16 for the full replacement. Each sheet is one voice. All 16 numbered sheets map to a body preset in Casting.csv. Capital ships also use banks 5 to 7 and 10. Bank 10 also records the shared PA. Use Gaps only for an incremental session. It repeats the new takes from those sixteen sheets.
2. Read the Spoken column. The Take column is the filename stem. Keep ship and squadron names as individual clean calls. For “This is” use leading intonation and for “Leader”, “Flight” and the numbers use closing intonation. Use spoken digits for numbered wing positions. Keep the bare ship name neutral enough to precede a PA call. Squadrons and Callsigns are coverage lists, not additional takes.
3. Use PA for ship, school, base and navigation lines. Record each shared body once in voice 10. The ship name is already a radio take. Mentor and Varkesh use School_01 through School_09, never a jump call. Keep the separate existing Orion, Manticore and GroundBase masters as reference. Verify delivery with “Mentor” followed by School_01 and “Tir Varen” followed by Routine_02.
4. Scripts collects the revised flight school, Phase 8 assignments, transfer stations and agent briefings. The voice or faction column is a casting guide. See ArtSource/Audio/Vox/MissionBriefingReview/manifest.json for known briefing presets. Those are separate from numbered radio voices. Prioritise the updated FlightSchool-Retakes and Phase8-Audiate scripts over obsolete archived takes. SceneReview is an audit of current captions and briefings, including screen-only text. Do not record every event blindly. Check the four older takes flagged in Docs/Alpha/Formation-Voice-Review.md.

## Integration

Import reviewed sound waves to the UE asset names shown on each sheet. Preserve casing and punctuation in the existing Unreal targets. New PA bodies go to /Game/Audio/Announcements/Carrier. Regenerate the sheets with python -B Script/BuildVoiceBatch.py from the project root. Only after importing and listening to the complete takes run python -B Script/BuildVoiceBatch.py --index-imports and rebuild. This second command checks package presence, not spoken content. It keeps the original lookup paths and enables each additional radio bank only when its sheet is present. Recheck assembled calls in the packaged client, including interruptions and a missing phrase. Never substitute a different speaker mid-call.

## Cross-check before recording

RadioCommands traces each spoken variant to RadioMessage.cpp and lists the original indexed voice banks. VoxText includes all localized vox entries in Content/GameData/Content/content.txt. Action wording takes precedence over old display typos. Keep lookup IDs intact, and reuse the corrected takes for duplicate aliases after review. For example, "resume mission" has the incorrect historic caption "Request mission".

Ceremonies contains the faction award and promotion scripts. NonRadioInventory tracks packaged non-radio audio candidates separately from the recording sheets. "Listen and transcribe" means a trustworthy matching transcript was not found. Some may be non-speech. ArchiveReview is a one-time extract of seven original design documents from the Starshatter source archive. Use only for comparison with current missions, not as current dialogue.

The final clip count is lower than the sum of all sheets. Indexes, review rows, aliases and duplicate variants are not extra recording requests. Eight existing briefing presets are documented. The other eight need casting. Bank assignments are for the new session, not inferred actor identities for the legacy WAV files. Pilot rosters and fully authored game data are the source of names. Custom player names are outside this list.

## Ground ATIS

Record ATIS.csv once with Florence for all ground stations. Keep the number fragments neutral and trim silence at both ends. Import each take with the exact lowercase package name shown in the sheet. Request ATIS remains readable when any required clip is absent. No carrier ATIS.

Example for voice direction only

Janek Station information Alpha. One two zero zero Zulu. Wind two seven zero at one fife knots. Visibility ten miles. Ceiling two thousand broken. Temperature two zero, dew point one zero. Altimeter two niner two zero. Runway tree one in use. Advise on initial contact you have information Alpha.
