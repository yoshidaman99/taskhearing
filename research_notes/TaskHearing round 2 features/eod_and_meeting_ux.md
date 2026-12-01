# End-of-day summary and meeting-recording UX conventions

Scope: what a good end-of-day (EOD) / shutdown summary shows and how it is triggered; how meeting recorders separate an explicit meeting from ambient capture, show that recording is live, let users edit details afterwards, and support transcript search by words and speaker. Research done 2026-11-26 with about 15 tool calls; most sources are official help centres, plus some university IT guides and third-party walkthroughs (marked).

## 1. What does an EOD / shutdown summary contain, and how is it triggered?

### Takeaway
The common pattern across Sunsama, Akiflow and Todoist is: (a) list what was completed today, (b) show how time was spent or progress against a goal, (c) walk through each unfinished task and decide whether it rolls to tomorrow, gets rescheduled or gets dropped, (d) a short reflection (custom prompts or a day rating), and (e) set an intention for tomorrow. It is triggered by a user-set end-of-day time that raises a notification or reminder, and it can always be opened by hand. A missed shutdown is folded into the next morning's planning so nothing is lost.

### Cited Findings
**Sunsama**
- During morning planning the user chooses when to stop working; at that time an in-app notification prompts them to shut down the day. The shutdown opens a "daily wrap" to review the day's work and reflect. — [Sunsama help: daily shutdown (legacy page)](https://help.sunsama.com/docs/daily-shutdown); [Sunsama changelog: daily shutdown](https://roadmap.sunsama.com/changelog/daily-shutdown)
- Reflection prompts can be customised: open the daily shutdown, go to the daily wrap, click the settings cog, open the "Prompts" tab, then write and enable prompts, which apply to all future shutdowns. — [Sunsama help](https://help.sunsama.com/docs/daily-shutdown)
- If yesterday's shutdown was skipped, the user first reviews yesterday's tasks and marks incomplete items done or edits them before planning today (older help page; may be superseded). — [Sunsama help (legacy)](https://help.sunsama.com/docs/daily-shutdown)
- Evening planning mode merges shutdown and planning into one flow; the separate "when do you end your day" setting was removed for that mode, and the automatic trigger can be snoozed. — [Sunsama help: Evening Daily Planning](https://help.sunsama.com/docs/evening-daily-planning)
- Sunsama's blog describes a five-step shutdown: brain-dump loose thoughts; mark completed work; decide on each unfinished task (tomorrow, a later day, or drop it), noting that in Sunsama incomplete tasks roll forward automatically and the user confirms or prunes them; set one intention for tomorrow; close the day. — [Sunsama blog: The Shutdown Ritual](https://sunsama.com/blog/the-shutdown-ritual)
- There is a public feature request to customise shutdown/wrap-up prompts further, so users care about this. — [Sunsama roadmap](https://roadmap.sunsama.com/improvements/p/customize-shutdown-wrap-up-prompts)

**Akiflow**
- Daily Shutdown is one of two optional daily rituals (with Daily Planning). Its steps: check the tasks completed today, look at how time was spent, then rate the day. — [Akiflow help: Rituals](https://akiflow.featurebase.app/en/help/articles/0805246-rituals); [Akiflow Rituals (Notion)](https://akiflow.notion.site/Rituals-686dbfc5a90e4e6e97b1ade5b0e80fce)
- The shutdown time can be set per day; reminders live under Settings > Rituals. — [Akiflow help: Rituals](https://akiflow.featurebase.app/en/help/articles/0805246-rituals)
- A missed Daily Shutdown becomes the first step of the next day's Daily Planning. — [Akiflow help: Rituals](https://akiflow.featurebase.app/en/help/articles/0805246-rituals)
- A November 2024 changelog added Day Rating, shutdown reminders, weekly rituals, goals and quick notes. — [Akiflow changelog, Nov 11 2024](https://product.akiflow.com/changelog/explodinghead-new-weekly-rituals-goals-ratings-and-quick-notes)

**Todoist**
- The Productivity view shows total tasks completed; a Daily tab (tasks done today and whether the daily goal was met); a Weekly tab (this week's progress against a weekly goal, plus a 4-week breakdown); current and longest streaks; a completed-task chart for the last 7 days, coloured by project with a line marking the daily goal; and Karma points and level. A link opens the full list of completed tasks. — [Todoist help: Use the Productivity view](https://todoist.com/help/articles/use-the-productivity-view-in-todoist-6S63uAa9)
- Setting a goal to 0 turns it off; Karma can be switched off in Settings > Productivity; points are lost when tasks are 4+ days overdue; Vacation mode and days off protect streaks. — [Todoist help: Introduction to Karma](https://todoist.com/help/articles/introduction-to-karma-OgWkWy)
- Todoist publishes guidance on a work shutdown ritual, but the Productivity view itself is passive (the user opens it) and has no timed end-of-day prompt in the sources found. — [Todoist: work shutdown ritual](https://todoist.com/inspiration/end-work-day)

**Things 3 / Motion**
- Things exposes a Logbook as a built-in list, and completed to-dos carry a completion date (URL-scheme docs). — [Things URL scheme support](https://culturedcode.com/things/support/articles/2803573/)
- A third-party Obsidian plugin pulls completed Things tasks into daily notes grouped by completion date, which suggests the Logbook is effectively a date-grouped completed archive. — [Obsidian Things Logbook plugin](https://community.obsidian.md/plugins/things-logbook)

### Inferences
- An EOD summary for TaskHearing would match these apps if it showed: tasks finished today; tasks created today; focus/time spent (Akiflow and Sunsama both review time); unfinished tasks with a per-task choice (tomorrow / pick date / drop), defaulting to roll-over; one or two reflection prompts or a 1-5 day rating; and a "tomorrow's one thing" field.
- Trigger: a user-set end-of-day time sends a notification (tray toast), plus a manual "End my day" button. A missed shutdown should appear at the start of the next day instead of being lost.
- Gamified streaks and Karma (Todoist) are optional; Todoist lets users turn them off, which suggests some users find them distracting.
- Things-style Logbook: completed items grouped by date as the history behind the EOD view.

### Gaps
- Motion: no official source found describing a daily recap or shutdown screen (only a ClickUp comparison mentioning "daily rituals"); not verified.
- Things 3: no official help page describing Logbook behaviour (when items move, grouping) was retrieved; the description above is inferred.
- Sunsama's current (non-legacy) shutdown screens, such as whether they show planned-vs-actual time totals, could not be confirmed from a fetched official page; the features page did not describe them.
- Whether any of these apps shows "tasks created today" as a metric was not found; it may be a TaskHearing-specific addition.

## 2. Meeting recorders: start/stop UX, always-visible recording indicator, editing details afterwards, separating meetings from ambient capture

### Takeaway
Meeting tools treat a meeting as a named object with a clear start and stop: started from a calendar event, a notification or a record button; stopped by a stop button or by auto-detecting that the call ended or audio stopped. While it is live there is a persistent indicator (Granola's animated bars plus a floating pill when the app is in the background; Zoom's sparkle icon; Limitless's hardware LED). Afterwards the title (auto-filled from the calendar), speaker names and AI notes are all editable. Ambient "record everything" capture (Limitless) is kept apart from meetings, and automatic meeting detection was a frequently requested addition.

### Cited Findings
**Granola (bot-free desktop recorder)**
- Transcription starts only when the user opens the meeting's note, clicks "+ New Note", clicks a meeting notification, or opens an upcoming calendar meeting (which starts transcription at the scheduled time). — [Granola docs: Transcription](https://docs.granola.ai/help-center/taking-notes/transcription.md)
- It stops via a stop button, after 15 minutes with no new audio, when the computer sleeps, or when it detects the call ended. For ad-hoc calls with no scheduled end it relies on the call app releasing the microphone, so users should press stop manually. — [Granola docs: Transcription](https://docs.granola.ai/help-center/taking-notes/transcription.md)
- Live indicator: green animated bars at the bottom of the note while capturing; when another app is in front, a floating live-meeting indicator appears at the right edge of the screen (can be disabled in Settings > Preferences > General). — [Granola docs: Transcription](https://docs.granola.ai/help-center/taking-notes/transcription.md)
- Speakers: uses participants' display names from Meet/Zoom/Teams where available; otherwise the microphone is labelled "Me" (green bubbles) and system audio "Them" (grey bubbles). — [Granola docs: Transcription](https://docs.granola.ai/help-center/taking-notes/transcription.md)
- Calendar sync fills attendee names and the meeting title, which are used to title the note automatically. — [Granola docs (llms-full)](https://docs.granola.ai/llms-full.txt)
- Enhanced (AI) notes are edited by clicking into them; AI text turns from grey to black once the user edits it, showing what is human-edited. Re-enhancing from raw notes regenerates the notes and can overwrite manual edits. — [Granola docs: Editing your enhanced notes](https://www.granola.ai/docs/docs/101/afteryourmeeting/editing-your-enhanced-notes)

**Otter.ai** (mostly third-party guides)
- The web app's record button is top-right; recording shows a bottom bar with pause and a black-square stop; stopping auto-saves to Conversations. On mobile the record button is bottom-right. — [All Things How: how to use Otter](https://allthings.how/how-to-use-otter-ai/); [Silicon Republic guide](https://siliconrepublic.com/advice/otter-voice-transcription-how-to-use)
- New recordings default to the title "Note"; the user renames by clicking the title. An "edit conversation" mode fixes transcript errors, and unknown speakers are identified by clicking them in the editor. — [All Things How](https://allthings.how/how-to-use-otter-ai/); [Zapier: Otter for support automation](https://zapier.com/es/blog/otter-ai-customer-support-automation)

**Zoom AI Companion**
- A sparkle icon in the top-right corner lights up while AI Companion (Meeting Summary / Questions) is active and stays dark otherwise; clicking or hovering shows which features are on and whether a transcript is being generated. — [Zoom AI whitepaper: user transparency and notice](https://library.zoom.com/ai/ai-whitepaper/user-transparency-and-notice); [Stanford UIT](https://uit.stanford.edu/service/zoom/ai)
- Participants get a notification on join; some deployments require each participant to accept an AI disclaimer or leave (Stanford says this applies from 2026); participants can ask the host to turn it off. — [Northwestern KB](https://services.northwestern.edu/TDClient/30/Portal/KB/PrintArticle?ID=2891); [UC Davis](https://iet.ucdavis.edu/node/10691); [U-M ITS](https://its.umich.edu/communication/videoconferencing/zoom/update/new-ai-companion-features-u-m-zoom)

**Microsoft Teams (Recap)**
- After the meeting, Recap gives AI notes and follow-up tasks, chapters/topics, and timeline markers (screen shares, join/leave, @mentions of the user's name) that jump playback to that moment. Editing is limited: the drafted recap email can be edited, and selective deletion of recap content is not available. — [Microsoft Support: Meeting recap in Teams](https://support.microsoft.com/office/meeting-recap-in-microsoft-teams-c2e3a0fe-504f-4b2c-bf85-504938f110ef)

**Limitless (ambient wearable)**
- Pendant marketed as recording everything you hear; an LED shows when it is recording, and a "Consent Mode" plays an audio notice to others. — [Tom's Guide](https://www.tomsguide.com/ai/forget-the-humane-ai-pin-this-new-ai-pendant-from-limitless-actually-looks-useful); [TechCrunch](https://techcrunch.com/2024/04/17/a16z-backed-rewind-pivots-to-build-ai-powered-pendant-to-record-your-conversations)
- Users asked for automatic meeting detection (auto-record virtual meetings, or notify the phone when a meeting is detected); the idea is merged and locked on the feedback board, with no confirmation it shipped. — [Limitless feedback board](https://feedback.limitless.ai/board/automatic-meeting-detection)
- Sources conflict on whether recording is fully always-on or gated by voice-activity detection. — [Vibe.us comparison (competitor marketing)](https://vibe.us/blog/vibe-dot-vs-limitless-pendant/) vs [Tom's Guide](https://www.tomsguide.com/ai/forget-the-humane-ai-pin-this-new-ai-pendant-from-limitless-actually-looks-useful)
- Claim that Meta acquired Limitless in December 2025 and stopped sales comes only from a competitor's blog; not independently verified here. — [Vibe.us](https://vibe.us/guides/vibe-dot-plaud-pocket-soundcore-business-comparison)

### Inferences
- For an app that listens all day, the clean separation is two modes: ambient capture (always on, low prominence, feeds the day log/EOD) and a meeting (explicit start, its own named record with title, attendees, transcript, summary). Starting a meeting should not stop ambient listening; it should mark a time range and promote that audio into a meeting object.
- Running-meeting indicator conventions: an elapsed timer and a red or animated dot in the app; a floating mini-indicator or tray state when the app is in the background (Granola); one-click stop. Auto-stop after N minutes of silence (Granola uses 15) prevents forgotten meetings from running for hours, ideally with a prompt before stopping.
- Editable after the meeting: title (pre-filled from calendar or a "Meeting at 14:00" default; Otter defaults to "Note"), attendees and speaker names (renaming one label should update every line, as Fireflies does), and summary. Grey-to-black styling for AI text vs human edits (Granola) is a good way to show what was edited. Warn before regenerating a summary would overwrite edits.
- Without diarisation, Granola's "Me" (mic) vs "Them" (system audio) is a good fallback labelling.

### Gaps
- Otter's official help centre pages on the live recording timer and indicator were not retrieved; whether Otter shows an elapsed timer is unconfirmed.
- Teams' in-meeting recording banner and red-dot indicator were not fetched from an official page (well known, but not cited here).
- Fireflies' in-app start/stop and indicator UX was not researched (it mainly joins as a bot).
- No source confirmed how Limitless's app visually separates meetings from ambient "lifelogs" in its UI.

## 3. Transcript search: by words, by speaker, jump to the moment

### Takeaway
The standard is a search box in the transcript panel. Clicking a result scrolls to that line and plays the audio from that timestamp, after which the transcript scrolls along with playback. Speaker-level navigation is less common and often a premium feature: Teams Premium's Speakers view plays one person's segments; others offer speaker talk-time analytics and renaming of speaker labels rather than a true "only this speaker" filter. Search across meetings is done by people, topics and date filters.

### Cited Findings
- Fireflies: type in the "Search Transcript" box and press Enter; click a result to play the recording from that point; close search to have the transcript follow playback. — [Fireflies guide: search within transcripts](https://guide.fireflies.ai/articles/2014980251-how-to-search-within-meeting-transcripts)
- Fireflies: meeting-level search can filter by Host and Participant; Smart Search panel shows speaker talk-time distribution and words per minute; renaming "Speaker 1" updates every line. — [Fireflies: how to search and find meetings](https://guide.fireflies.ai/hc/en-us/articles/25487465200529-How-to-search-and-find-your-meetings); [Fireflies conversation intelligence](https://guide.fireflies.ai/articles/2608597716-understand-fireflies-analytics-and-conversation-intelligence); [GoTranscript walkthrough of speaker labelling](https://gotranscript.com/public/enhancing-transcript-accuracy-with-fireflies-speaker-labeling)
- Teams: the transcript pane shows who said what; the Speakers view (Teams Premium) shows who spoke when, and clicking a speaker's bar plays their segments; @mention markers jump to where the user's name was said (only works if the transcript name matches the display name). — [Microsoft Support: Meeting recap](https://support.microsoft.com/office/meeting-recap-in-microsoft-teams-c2e3a0fe-504f-4b2c-bf85-504938f110ef)
- Teams: basic transcript keyword search is not Premium, while speaker search and other AI transcript features are (per a Microsoft employee in a forum); jumping to a transcript line plays the recording from that moment. — [Microsoft Tech Community: transcription value](https://techcommunity.microsoft.com/t5/nonprofit-techies/beyond-the-basics-how-to-get-more-value-from-transcription-in/ba-p/4483115)
- Microsoft Search can find meetings by spoken text, but indexing can lag 15 minutes to a day. — [Office 365 IT Pros](https://office365itpros.com/2021/09/08/how-microsoft-search-finds-spoken-text-teams-meeting-transcripts)
- Granola: the transcript panel has word/phrase search; a Chat feature searches across meetings by topic, person, company or date. — [Granola docs: Transcription](https://docs.granola.ai/help-center/taking-notes/transcription.md); [Granola blog: chat with your meetings](https://www.granola.ai/blog/chat-with-meetings-search-analyze-ai-2026)
- Otter: speakers are separated into labelled blocks; a speaking-time percentage breakdown per participant exists; chat beside the transcript can search its text. — [Zapier](https://zapier.com/es/blog/otter-ai-customer-support-automation); [Contrary Research](https://research.contrary.com/company/otter)

### Inferences
- A minimal good implementation: a search field with match highlighting and next/previous match counts; a speaker dropdown or chips (All / Me / Them / named speakers) that filters transcript lines; clicking a line or match seeks audio to that timestamp; and global search across meetings with filters for speaker, date range and meeting vs ambient.
- Because TaskHearing runs locally, speaker filtering can simply hide lines with other speaker labels. This is cheap and more useful than the analytics-only approach.
- Show the timestamp on each line and keep the transcript scrolling with playback, while letting the user scroll freely during a search (Fireflies' model).

### Gaps
- No official Otter help article on in-transcript keyword search or a speaker filter was found; Otter's exact behaviour is unconfirmed.
- No official evidence was found of a strict "show only this speaker's lines" filter in Fireflies or Granola; Teams Premium's Speakers view is the closest documented equivalent.
- Accessibility and keyboard shortcuts for transcript search were not researched.
