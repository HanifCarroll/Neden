export const questions = [
  {
    question: "Does Neden come with videos or subtitles?",
    answer:
      "Bring your own videos and subtitle files. Neden is a player, not a streaming service. You can load a subtitle track in the language you’re learning and a second track for translation.",
  },
  {
    question: "Which AI providers work, and what does it cost?",
    answer:
      "Neden works with OpenAI, DeepSeek, Anthropic, or any OpenAI-compatible or local endpoint such as Ollama. Video playback, dual subtitles, and the searchable transcript are 100% free without an AI key; word and line lookups with DeepSeek or mini models typically cost fractions of a cent per episode.",
  },
  {
    question: "Which languages and video formats are supported?",
    answer:
      "Neden works with any language supported by your subtitles and AI model, including stem-and-suffix breakdowns for inflected languages like Turkish. Playback is powered by mpv and supports MKV, MP4, WebM, SRT, ASS, and embedded subtitle tracks.",
  },
  {
    question: "How do flashcards and lookup history work?",
    answer:
      "Save flashcards locally inside Neden while you watch, and optionally log your lookups locally as JSONL files for external spaced-repetition tools.",
  },
  {
    question: "Do I need an AI account?",
    answer:
      "Playing videos, reading subtitles, and replaying lines work without AI. For word definitions, explanations, and follow-ups, use Neden Cloud when it is available, bring your own API key, or connect a compatible endpoint. Your own provider may charge for requests.",
  },
  {
    question: "Where does my data go?",
    answer:
      "Your playback history, settings, and flashcards stay on your computer. API keys use the operating system’s credential store. When you request an AI explanation, the selected text and nearby subtitle context go to your configured provider.",
  },
  {
    question: "Can I use Neden with IINA?",
    answer:
      "Yes. The repository also includes the original Neden plugin for IINA on macOS. The standalone desktop player has its own interface and release process; see the repository for plugin installation instructions.",
  },
]
