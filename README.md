# JamTUI

Terminalowy odtwarzacz muzyki (C++23). Wyszukuje utwory w Jamendo albo Deezerze, pobiera MP3 do pamięci RAM (bez plików tymczasowych) i odtwarza je w terminalu. Gra też internetowe radio na żywo (m.in. Radio 1.7, studenckie radio AGH), pokazuje teksty piosenek i pamięta ulubione oraz playlisty.

> Uzupełnij pola oznaczone **[TODO]** przed oddaniem projektu.

![JamTUI preview](jamtui_preview.png)

W lewym dolnym rogu jest okładka albumu (tu jako `▀`: w terminalu każdy znak to dwa kolorowe piksele), obok wizualizator widma.

## Funkcje

- Wyszukiwanie utworów i presety gatunków (Jamendo: pełne utwory, Deezer: 30-sekundowe fragmenty bez klucza API).
- Zmiana źródła w trakcie działania (F9). Ostatnie wyszukiwanie powtarza się w nowym źródle, a grający utwór nie jest przerywany.
- Odtwarzanie MP3 prosto z bufora w pamięci (miniaudio), pasek postępu, głośność, pauza, następny/poprzedni, przewijanie o 5 s.
- Następny utwór z kolejki jest pobierany w tle, więc między utworami nie ma przerwy na ładowanie.
- Kolejka z trybami powtarzania (wyłączone / wszystkie / jeden utwór).
- Lokalne filtrowanie i sortowanie wyników (wykonawca / tytuł / czas) bez ponownego zapytania do API.
- Pełnoekranowy interfejs FTXUI: gatunki, wyszukiwarka, filtr, lista utworów, pasek postępu, głośność.
- Wizualizator widma na żywo: własne FFT (radix-2, okno Hanna) z próbek, które właśnie słychać, słupki z rozdzielczością 1/8 znaku, opadające szczyty, ok. 20 klatek/s.
- Okładka albumu narysowana w terminalu półblokami `▀` (dwa piksele na znak, true color). Pobierana w tle razem z utworem, dekodowana w pamięci (stb_image).
- Pięć motywów kolorystycznych (`default`, `synthwave`, `matrix`, `ocean`, `light`), przełączanych klawiszem `t` i zapamiętywanych w `jamtui.conf`.
- Obsługa myszy: klik na pasku postępu przewija, kółko nad odtwarzaczem zmienia głośność, klik na okładce pauzuje, podwójny klik na utworze lub pozycji w lewym panelu ją otwiera.
- Radio internetowe na żywo: trzecie źródło (Radio Browser, darmowe, bez klucza) i zakładka „Radio” z Radiem 1.7 (studenckie radio AGH) oraz kilkoma stacjami z Krakowa. Strumień jest dekodowany w trakcie pobierania, a tytuł aktualnie granego utworu pochodzi z metadanych ICY stacji.
- Biblioteka w `~/.config/jamtui/library.json`: ulubione (`f`), playlisty (`a` dodaje utwór, `x` usuwa), historia odtwarzania i ostatnie wyszukiwania (↑/↓ w polu „Szukaj”). Zakładka „Moje” w lewym panelu. Listy mogą mieszać źródła: każdy utwór pamięta, skąd pochodzi.
- Ulubione z Deezera działają także po kilku dniach: link do fragmentu ma token ważny kilka godzin, więc po błędzie 403 program pobiera świeży link po ID utworu.
- Teksty piosenek z lrclib.net (`l`). Dla pełnych utworów z Jamendo tekst zsynchronizowany podświetla bieżącą linijkę. Dla fragmentów z Deezera i radia tekst jest pokazywany bez synchronizacji (nie wiadomo, od którego miejsca piosenki gra dźwięk). Dla radia tekst zmienia się razem z utworem na antenie.
- Losowa kolejność (shuffle, `m`) obok trybów powtarzania.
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

### Sanitizery

Opcja `JAMTUI_SANITIZE` buduje program z sanitizerami GCC/Clang. Program jest wtedy wolniejszy, ale w trakcie działania sam wykrywa błędy, których kompilator nie widzi:

- `address,undefined`: wyjście poza tablicę, użycie zwolnionej pamięci, wycieki, niezdefiniowane zachowanie (np. przepełnienie `int`),
- `thread`: wyścigi danych między wątkami (UI, timer, pula robocza, wątek audio, wątek dekodujący radio, wątek pobierający strumień).

```bash
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DJAMTUI_SANITIZE=address,undefined
cmake --build build-asan -j && ctest --test-dir build-asan
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DJAMTUI_SANITIZE=thread
cmake --build build-tsan -j && ctest --test-dir build-tsan
```

Każdy sanitizer buduj w osobnym katalogu (`address` i `thread` nie łączą się ze sobą).

Przy małej ilości RAM (np. WSL) buduj mniejszą liczbą wątków: `cmake --build build -j2`.

## Uruchomienie

Bez opcji `--play`, `--queue` i `--cli` program uruchamia interfejs terminalowy. Bez klucza Jamendo startuje z Deezerem. Źródła przełącza klawisz F9: Jamendo (tylko z kluczem), Deezer i Radio.

```bash
# interfejs, bez klucza API (30-sekundowe fragmenty):
./build/jamtui --provider deezer
./build/jamtui --provider deezer --search "daft punk"

# tryb konsolowy: wypisz wyniki i zagraj pierwszy utwór
./build/jamtui --provider deezer --search "daft punk" --play 1

# radio na żywo w konsoli (Ctrl+C kończy):
./build/jamtui --provider radio --search "Radio 1.7" --play 1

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

Program szuka pliku w bieżącym katalogu, a potem w `~/.config/jamtui/jamtui.conf`. Inną ścieżkę podaje się opcją `--config`. W pliku można też ustawić `provider`, `volume`, `theme`, `spectrum` i `cover`. Kolejność ważności: wiersz poleceń, zmienna `JAMENDO_CLIENT_ID`, plik.

Motyw wybrany klawiszem `t` jest zapisywany w wczytanym pliku (zmienia się tylko linia `theme = ...`, reszta pliku zostaje bez zmian). Jeśli żaden plik nie został wczytany, program tworzy `~/.config/jamtui/jamtui.conf`.

| Opcja | Znaczenie |
|---|---|
| `-h`, `--help` | pomoc |
| `--provider` | źródło na start: `jamendo` (domyślnie, jeśli jest klucz) lub `deezer` |
| `--client-id` | klucz Jamendo (albo zmienna `JAMENDO_CLIENT_ID`, albo plik `jamtui.conf`) |
| `--config` | ścieżka do pliku konfiguracyjnego |
| `-s`, `--search` | fraza do wyszukania |
| `-p`, `--play` | numer utworu z wyników (od 1) |
| `--volume` | głośność 0–100 (domyślnie 70) |
| `--theme` | motyw: `default`, `synthwave`, `matrix`, `ocean`, `light` |
| `--spectrum` | wizualizator widma: `true` / `false` (domyślnie `true`) |
| `--cover` | okładka albumu: `true` / `false` (domyślnie `true`) |
| `-q`, `--queue` | zagraj wszystkie wyniki po kolei (tryb konsolowy) |
| `--cli` | wypisz wyniki w konsoli zamiast uruchamiać interfejs |

### Klawisze w interfejsie

Każda akcja ma klawisz funkcyjny i literę. Litery działają, gdy kursor nie stoi w polu „Szukaj” ani „Filtr”. Przydają się w terminalach, które zabierają klawisze funkcyjne dla siebie. Terminal w VS Code przechwytuje na przykład F1.

| Klawisz | Działanie |
|---|---|
| strzałki, Tab | poruszanie się między panelami |
| `1` / `2` / `3` | zakładki lewego panelu: Gatunki / Moje / Radio |
| Enter na gatunku | popularne utwory z gatunku (w źródle Radio: stacje z tym tagiem) |
| Enter w zakładce „Moje” | ulubione, historia, playlista albo nowa playlista |
| Enter w zakładce „Radio” | stacja z listy; ostatnia pozycja przełącza wyszukiwarkę na stacje |
| Enter w polu „Szukaj” | wyszukanie frazy (czyści filtr lokalny) |
| ↑ / ↓ w polu „Szukaj” | ostatnie wyszukiwania |
| pole „Filtr” | lokalne zawężanie listy |
| Enter na utworze | odtwarzanie; widoczna lista staje się kolejką |
| F2 / spacja | odtwarzaj / pauza (radio: wyłącz; ponowne włączenie łączy od „teraz”) |
| F3 / `p`, F4 / `n` | poprzedni / następny |
| Ctrl+← / Ctrl+→, `,` / `.` | przewiń o 5 s do tyłu / do przodu |
| F5 / `r` | powtarzanie: wyłączone, wszystkie, jeden |
| `m` | losowa kolejność (shuffle) |
| F6 / `s` | stop |
| F7 / `o`, F8 / `d` | klucz sortowania / kierunek sortowania |
| F9 / `z` | zmiana źródła: Jamendo (tylko z kluczem) / Deezer / Radio |
| `f` | dodaj do ulubionych / usuń z ulubionych (utwór pod kursorem albo grający) |
| `a` | dodaj utwór do playlisty (można od razu utworzyć nową) |
| `x` / Delete | usuń utwór z pokazanej listy ulubionych, playlisty lub historii; w zakładce „Moje” dwa razy `x` usuwa playlistę |
| `l` | tekst piosenki zamiast listy utworów |
| `v` / `c` / `t` | widmo / okładka / następny motyw |
| F1 / `?` | pomoc (Esc, F1 lub `?` zamyka) |
| F10 / `q`, Ctrl+C | wyjście |

### Mysz

| Akcja | Działanie |
|---|---|
| klik na pasku postępu | przewinięcie w to miejsce utworu |
| kółko nad dolnym panelem | głośność ±5% |
| klik na okładce | odtwarzaj / pauza |
| podwójny klik na utworze / w lewym panelu | odtworzenie / otwarcie gatunku, listy lub stacji |
| klik na zakładce | Gatunki / Moje / Radio |
| klik na przyciskach, suwaku, liście | jak zwykle w FTXUI |

Okładka wygląda najlepiej w terminalu z obsługą true color (Windows Terminal, VS Code, większość nowych terminali). W starszych FTXUI zaokrągla kolory do palety 256.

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
| stb_image | dekodowanie okładek JPEG/PNG z pamięci |
| Radio Browser API | katalog stacji radiowych (HTTP, bez biblioteki) |
| lrclib.net API | teksty piosenek (HTTP, bez biblioteki) |
| Catch2 v3 | testy jednostkowe |

## Zagadnienia C++ z zajęć

Deklaruję cztery zagadnienia (po 0.25 pkt):

| Zagadnienie | Pliki i linie |
|---|---|
| `std::expected` | `include/jamtui/core/error.hpp:41-49` (`Result<T>`, `fail`), `src/core/parsing.cpp:50`, `:112`, `:121`, `src/net/http.cpp:21-58`, `src/audio/AudioPlayer.cpp:254`, `src/core/library.cpp` (`libraryFromJson`), `src/core/lyrics.cpp` (`parseLrclibResponse`) |
| `std::ranges` / `std::views` | `src/core/track_filter.cpp:19` (`ranges::search`), `:29` (`views::filter`), `:33-35` (`ranges::stable_sort` z projekcją), `src/core/lyrics.cpp:72` (`stable_sort` z projekcją na `&LyricLine::time`), `:85` (`upper_bound`), `src/core/play_queue.cpp:23` (`ranges::shuffle`) |
| `std::variant` + `std::visit` | `include/jamtui/core/player_state.hpp:19-39` (`PlayerState`, `Overloaded`, `statusLine`), `include/jamtui/core/provider.hpp:37-76`, `src/app/AppController.cpp:13` (`trackOf`), `src/ui/MainWindow.cpp:92` (`stateColor`) |
| Koncepty (`concepts`, `requires`) | `include/jamtui/core/provider.hpp:23` (`concept MusicProvider`), `:35-71` (`requires`), `include/jamtui/core/music_source.hpp:34` (`concept LiveProvider`: opcjonalna zdolność), `:47` (`if constexpr` z konceptem wybiera gałąź dla każdego providera) |

Dodatkowo w kodzie: `operator<=>` (`track.hpp`), `std::chrono` (`time_format.hpp`, `Scheduler`, LRC), perfect forwarding (`Scheduler.hpp:35`, `editLibraryLocked`), fold expressions (`requires(MusicProvider<Ps> && ...)`), `std::jthread` + `std::stop_token` (wątek animacji `src/ui/MainWindow.cpp:250`, wątek dekodujący radio `src/audio/AudioPlayer.cpp:97`, `:283`), `std::span` i `std::complex` (FFT w `src/core/spectrum.cpp`, `AudioOutput::recentSamples`, `LiveStream::read`), atomowy bufor pierścieniowy bez blokad (`src/audio/AudioPlayer.cpp`, `tap`/`recentSamples`), kolejka producent-konsument na `condition_variable` (`src/net/IcyStream.cpp`), copy-on-write biblioteki przez `shared_ptr<const Library>` (`AppController`).

## Testy

`tests/` zawiera testy Catch2: parsery JSON (poprawne i uszkodzone dane, adresy okładek, stacje Radio Browser, pojedynczy utwór z Deezera), kolejka odtwarzania i losowa kolejność, filtrowanie i sortowanie, `<=>`, formatowanie czasu, `PlayerState`, wybór providera, FFT/widmo, skalowanie obrazu, edycja pliku konfiguracyjnego, biblioteka (ulubione, playlisty, historia, zapis i odczyt JSON), parser LRC i dopasowanie bieżącej linijki, demultiplekser ICY (metadane radia rozcięte w każdym możliwym miejscu) oraz `AppController` (wyszukiwanie, auto-przejście, powtarzanie, przewijanie, pobieranie z wyprzedzeniem, okładki, widmo, zmiana źródła, listy z kilku źródeł naraz, radio na żywo, teksty, shuffle, błędy, anulowanie spóźnionych żądań) na atrapach odtwarzacza, strumienia i sieci. Testy nie korzystają z sieci ani z dźwięku i przechodzą także pod ASan+UBSan oraz TSan.

## Źródła muzyki i licencje

- **Jamendo**: utwory na licencjach Creative Commons; API jest darmowe do zastosowań niekomercyjnych. Podawaj wykonawców (aplikacja wyświetla artystę przy każdym utworze).
- **Deezer**: publiczne API wyszukiwania, 30-sekundowe fragmenty. Lista pokazuje długość fragmentu, nie całego utworu. Sprawdź aktualne warunki użycia.
- **Radio Browser** (radio-browser.info): darmowy, otwarty katalog stacji. Program słucha publicznych strumieni MP3, tak jak zwykły odtwarzacz internetowego radia. Stacje AAC/HLS są pomijane, bo miniaudio dekoduje tylko MP3.
- **Radio 1.7** (radio17.pl): studenckie radio AGH, publiczny strumień `https://emisja.radio17.pl/stream` (MP3 128 kbps z tytułami utworów w metadanych ICY).
- **lrclib.net**: darmowa, otwarta baza tekstów (bez klucza).

Projekt edukacyjny, niekomercyjny. Aplikacja nie zapisuje pobranych utworów na dysku.

## AI Usage

**[TODO: dostosuj do tego, co faktycznie zrobiłeś/aś]**

- Narzędzie: Claude (Anthropic).
- Do czego użyto: przegląd wymagań projektu i wybór architektury, porównanie źródeł muzyki (API), szkielet repozytorium (`CMakeLists.txt`, warstwa `core`, parsery, providery, `AudioPlayer`, `Scheduler`, tryb konsolowy), testy jednostkowe Catch2, szkic README.
- Co zrobiłem/am samodzielnie: **[TODO: np. kontroler, interfejs FTXUI, testy ręczne, poprawki, przegląd i zrozumienie całego kodu]**.
- Weryfikacja: rdzeń i testy zostały skompilowane i uruchomione (52 przypadki); resztę sprawdziłem/am **[TODO]**.

## Autor

**[TODO: imię i nazwisko, numer albumu]**
