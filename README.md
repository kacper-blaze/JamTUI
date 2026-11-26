# JamTUI

Terminalowy odtwarzacz muzyki (C++23). Wyszukuje utwory w Jamendo albo Deezerze, pobiera MP3 do pamięci RAM (bez plików tymczasowych) i odtwarza je w terminalu.

> Uzupełnij pola oznaczone **[TODO]** przed oddaniem projektu.

```
╭────────────────────────────────────────────────────────────────────────────────────────────────────╮
│ JamTUI  źródło: Deezer (30 s previews)  Znaleziono 30 utworów                F1 pomoc  F10 wyjście │
│ Gatunki                  │ Szukaj: daft punk                                                       │
├──────────────────────────┤ Filtr:  Filtr lokalny...                                                │
│> pop                     ├─────────────────────────────────────────────────────────────────────────┤
│  rock                    │>   Daft Punk - Get Lucky (Radio Edit)  [04:08]                         ┃│
│  jazz                    │  ♪ Daft Punk - One More Time  [05:20]                                  ┃│
│  electronic              │    Daft Punk - Instant Crush (feat. Julian Casablancas)  [05:37]       ┃│
│  hip-hop                 │    The Weeknd - Starboy  [03:50]                                       ┃│
│  classical               │    Daft Punk - Veridis Quo  [05:45]                                    ┃│
│  ambient                 │    Daft Punk - Around the World  [07:09]                                │
│  metal                   │    Daft Punk - Giorgio by Moroder  [09:04]                              │
├──────────────────────────┤    Daft Punk - Harder, Better, Faster, Stronger  [03:46]                │
│Powtarzanie: wyłączone    │    Daft Punk - Robot Rock  [04:47]                                      │
│Sortowanie: brak          │    Daft Punk - Da Funk  [05:28]                                         │
├──────────────────────────┴─────────────────────────────────────────────────────────────────────────┤
│ Gra: Daft Punk - One More Time                                                                     │
│ 00:07 / 00:29 █████████████████████████                                                            │
│   |<     Play/Pause     >|     Stop    Powtarzaj                 Głośność ████               20%   │
╰────────────────────────────────────────────────────────────────────────────────────────────────────╯
```

## Funkcje

- Wyszukiwanie utworów i presety gatunków (Jamendo: pełne utwory, Deezer: 30-sekundowe fragmenty bez klucza API).
- Zmiana źródła w trakcie działania (F9). Ostatnie wyszukiwanie powtarza się w nowym źródle, a grający utwór nie jest przerywany.
- Odtwarzanie MP3 prosto z bufora w pamięci (miniaudio), pasek postępu, głośność, pauza, następny/poprzedni, przewijanie o 5 s.
- Następny utwór z kolejki jest pobierany w tle, więc między utworami nie ma przerwy na ładowanie.
- Kolejka z trybami powtarzania (wyłączone / wszystkie / jeden utwór).
- Lokalne filtrowanie i sortowanie wyników (wykonawca / tytuł / czas) bez ponownego zapytania do API.
- Pełnoekranowy interfejs FTXUI: gatunki, wyszukiwarka, filtr, lista utworów, pasek postępu, głośność.
- Pomoc: `jamtui --help` oraz klawisz F1 w aplikacji.

## Wymagania

- Kompilator z C++23 (`std::expected`): GCC ≥ 12 (testowane z 13 i 15), Clang z libc++/libstdc++ obsługującym `<expected>`.
- CMake ≥ 3.20, git (biblioteki są pobierane przez `FetchContent`).
- Boost ≥ 1.74 (`program_options`; Asio jest tylko nagłówkowe). Debian/Ubuntu: `sudo apt install libboost-all-dev`.
- OpenSSL z nagłówkami (`libssl-dev`), potrzebny cpr do HTTPS. Opcjonalnie `libcurl4-openssl-dev` i `-DJAMTUI_SYSTEM_CURL=ON`, żeby nie budować curla od zera.
- Linux/macOS z działającym urządzeniem audio (ALSA/PulseAudio/CoreAudio).
- WSL: dźwięk idzie przez serwer PulseAudio z WSLg. Jeśli lista się ładuje, ale nic nie gra, a `pactl list short sinks` się zawiesza, uruchom w PowerShell `wsl --shutdown` i otwórz WSL ponownie.

## Budowanie

```bash
git clone <adres-repozytorium> && cd JamTUI
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure     # testy jednostkowe
```

Tylko rdzeń i testy (bez cpr, Boost, FTXUI, miniaudio):

```bash
cmake -S . -B build -DJAMTUI_BUILD_APP=OFF
```

Przy małej ilości RAM (np. WSL) buduj mniejszą liczbą wątków: `cmake --build build -j2`.

## Uruchomienie

Bez opcji `--play`, `--queue` i `--cli` program uruchamia interfejs terminalowy. Bez klucza Jamendo startuje z Deezerem. Z kluczem dostępne są oba źródła i można je przełączać klawiszem F9.

```bash
# interfejs, bez klucza API (30-sekundowe fragmenty):
./build/jamtui --provider deezer
./build/jamtui --provider deezer --search "daft punk"

# tryb konsolowy: wypisz wyniki i zagraj pierwszy utwór
./build/jamtui --provider deezer --search "daft punk" --play 1

# Jamendo (pełne utwory) - darmowy client_id z https://devportal.jamendo.com:
export JAMENDO_CLIENT_ID=twoj_klucz
./build/jamtui --provider jamendo --search jazz --play 1
```

### Klucz Jamendo w pliku

Klucz można zapisać w pliku `jamtui.conf`. Plik jest w `.gitignore`, więc nie trafi do repozytorium.

```bash
cp jamtui.conf.example jamtui.conf   # potem wpisz swój client-id
./build/jamtui
```

Program szuka pliku w bieżącym katalogu, a potem w `~/.config/jamtui/jamtui.conf`. Inną ścieżkę podaje się opcją `--config`. W pliku można też ustawić `provider` i `volume`. Kolejność ważności: wiersz poleceń, zmienna `JAMENDO_CLIENT_ID`, plik.

| Opcja | Znaczenie |
|---|---|
| `-h`, `--help` | pomoc |
| `--provider` | źródło na start: `jamendo` (domyślnie, jeśli jest klucz) lub `deezer` |
| `--client-id` | klucz Jamendo (albo zmienna `JAMENDO_CLIENT_ID`, albo plik `jamtui.conf`) |
| `--config` | ścieżka do pliku konfiguracyjnego |
| `-s`, `--search` | fraza do wyszukania |
| `-p`, `--play` | numer utworu z wyników (od 1) |
| `--volume` | głośność 0–100 (domyślnie 70) |
| `-q`, `--queue` | zagraj wszystkie wyniki po kolei (tryb konsolowy) |
| `--cli` | wypisz wyniki w konsoli zamiast uruchamiać interfejs |

### Klawisze w interfejsie

Każda akcja ma klawisz funkcyjny i literę. Litery działają, gdy kursor nie stoi w polu „Szukaj” ani „Filtr”. Przydają się w terminalach, które zabierają klawisze funkcyjne dla siebie. Terminal w VS Code przechwytuje na przykład F1.

| Klawisz | Działanie |
|---|---|
| strzałki, Tab | poruszanie się między panelami |
| Enter na gatunku | popularne utwory z gatunku |
| Enter w polu „Szukaj” | wyszukanie frazy (czyści filtr lokalny) |
| pole „Filtr” | lokalne zawężanie listy |
| Enter na utworze | odtwarzanie; widoczna lista staje się kolejką |
| F2 / spacja | odtwarzaj / pauza |
| F3 / `p`, F4 / `n` | poprzedni / następny |
| Ctrl+← / Ctrl+→, `,` / `.` | przewiń o 5 s do tyłu / do przodu |
| F5 / `r` | powtarzanie: wyłączone, wszystkie, jeden |
| F6 / `s` | stop |
| F7 / `o`, F8 / `d` | klucz sortowania / kierunek sortowania |
| F9 / `z` | zmiana źródła: Jamendo / Deezer (tylko z kluczem Jamendo) |
| F1 / `?` | pomoc (Esc, F1 lub `?` zamyka) |
| F10 / `q`, Ctrl+C | wyjście |

Klucza API nie umieszczaj w repozytorium.

## Architektura

```
core (bez sieci/audio/wątków)  <-  app (AppController)
                               <-  net (cpr + providery)
                               <-  audio (miniaudio)
                               <-  runtime (Boost.Asio)
                                      ^
                          main / ui (FTXUI) składa całość
```

Szczegóły i zasady wielowątkowości: [docs/PLAN.md](docs/PLAN.md).

## Użyte biblioteki

| Biblioteka | Rola |
|---|---|
| FTXUI | interfejs terminalowy (główna biblioteka zewnętrzna) |
| miniaudio | dekodowanie MP3 z pamięci i odtwarzanie |
| cpr (libcurl) | zapytania HTTPS i pobieranie MP3 |
| nlohmann/json | parsowanie odpowiedzi API |
| Boost.Program_options | argumenty wiersza poleceń |
| Boost.Asio | timer 250 ms i pula wątków roboczych |
| Catch2 v3 | testy jednostkowe |

## Zagadnienia C++ z zajęć

Deklaruję cztery zagadnienia (po 0.25 pkt):

| Zagadnienie | Pliki i linie |
|---|---|
| `std::expected` | `include/jamtui/core/error.hpp:41-49` (`Result<T>`, `fail`), `src/core/parsing.cpp:48-107`, `src/net/http.cpp:21-58`, `src/audio/AudioPlayer.cpp:118-182` |
| `std::ranges` / `std::views` | `src/core/track_filter.cpp:19` (`ranges::search`), `:29` (`views::filter`), `:33-35` (`ranges::stable_sort` z projekcją) |
| `std::variant` + `std::visit` | `include/jamtui/core/player_state.hpp:19-39` (`PlayerState`, `Overloaded`, `statusLine`), `include/jamtui/core/provider.hpp:33-58`, `src/ui/MainWindow.cpp:70` (`stateColor`) |
| Koncepty (`concepts`, `requires`) | `include/jamtui/core/provider.hpp:22` (`concept MusicProvider`), `:32-56` (`requires`), `include/jamtui/core/music_source.hpp:27` |

Dodatkowo w kodzie: `operator<=>` (`track.hpp:21-26`), `std::chrono` (`time_format.hpp`, `Scheduler`), perfect forwarding (`Scheduler.hpp:35`), fold expressions (`requires(MusicProvider<Ps> && ...)`).

## Testy

`tests/` zawiera testy Catch2: parsery JSON (poprawne i uszkodzone dane), kolejka odtwarzania, filtrowanie i sortowanie, `<=>`, formatowanie czasu, `PlayerState`, wybór providera oraz `AppController` (wyszukiwanie, auto-przejście, powtarzanie, przewijanie, pobieranie z wyprzedzeniem, zmiana źródła, błędy, anulowanie spóźnionych żądań) na atrapach odtwarzacza i sieci. Testy nie korzystają z sieci ani z dźwięku.

## Źródła muzyki i licencje

- **Jamendo**: utwory na licencjach Creative Commons; API jest darmowe do zastosowań niekomercyjnych. Podawaj wykonawców (aplikacja wyświetla artystę przy każdym utworze).
- **Deezer**: publiczne API wyszukiwania, 30-sekundowe fragmenty. Lista pokazuje długość fragmentu, nie całego utworu. Sprawdź aktualne warunki użycia.

Projekt edukacyjny, niekomercyjny. Aplikacja nie zapisuje pobranych utworów na dysku.

## AI Usage

**[TODO: dostosuj do tego, co faktycznie zrobiłeś/aś]**

- Narzędzie: Claude (Anthropic).
- Do czego użyto: przegląd wymagań projektu i wybór architektury, porównanie źródeł muzyki (API), szkielet repozytorium (`CMakeLists.txt`, warstwa `core`, parsery, providery, `AudioPlayer`, `Scheduler`, tryb konsolowy), testy jednostkowe Catch2, szkic README.
- Co zrobiłem/am samodzielnie: **[TODO: np. kontroler, interfejs FTXUI, testy ręczne, poprawki, przegląd i zrozumienie całego kodu]**.
- Weryfikacja: rdzeń i testy zostały skompilowane i uruchomione (52 przypadki); resztę sprawdziłem/am **[TODO]**.

## Autor

**[TODO: imię i nazwisko, numer albumu]**
