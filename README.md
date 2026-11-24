# JamTUI

Terminalowy odtwarzacz muzyki (C++23). Wyszukuje utwory w Jamendo albo Deezerze, pobiera MP3 do pamięci RAM (bez plików tymczasowych) i odtwarza je w terminalu.

> Uzupełnij pola oznaczone **[TODO]** przed oddaniem projektu.

![zrzut ekranu](docs/screenshot.png) **[TODO: dodaj zrzut ekranu]**

## Funkcje

- Wyszukiwanie utworów i presety gatunków (Jamendo: pełne utwory, Deezer: 30-sekundowe fragmenty bez klucza API).
- Odtwarzanie MP3 prosto z bufora w pamięci (miniaudio), pasek postępu, głośność, pauza, następny/poprzedni.
- Kolejka z trybami powtarzania (wyłączone / wszystkie / jeden utwór).
- Lokalne filtrowanie i sortowanie wyników bez ponownego zapytania do API.
- Pomoc: `jamtui --help` oraz klawisz F1 w aplikacji **[TODO po napisaniu UI]**.

## Wymagania

- Kompilator z C++23 (`std::expected`): GCC ≥ 12 (testowane z 13), Clang z libc++/libstdc++ obsługującym `<expected>`.
- CMake ≥ 3.20, git (biblioteki są pobierane przez `FetchContent`).
- Boost ≥ 1.74 (`program_options`; Asio jest tylko nagłówkowe). Debian/Ubuntu: `sudo apt install libboost-all-dev`.
- OpenSSL z nagłówkami (`libssl-dev`), potrzebny cpr do HTTPS. Opcjonalnie `libcurl4-openssl-dev` i `-DJAMTUI_SYSTEM_CURL=ON`, żeby nie budować curla od zera.
- Linux/macOS z działającym urządzeniem audio (ALSA/PulseAudio/CoreAudio).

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

## Uruchomienie

```bash
# bez klucza API (30-sekundowe fragmenty):
./build/jamtui --provider deezer --search "daft punk" --play 1

# Jamendo (pełne utwory) - darmowy client_id z https://devportal.jamendo.com:
export JAMENDO_CLIENT_ID=twoj_klucz
./build/jamtui --provider jamendo --search jazz --play 1
```

| Opcja | Znaczenie |
|---|---|
| `-h`, `--help` | pomoc |
| `--provider` | `jamendo` (domyślnie) lub `deezer` |
| `--client-id` | klucz Jamendo (albo zmienna `JAMENDO_CLIENT_ID`) |
| `-s`, `--search` | fraza do wyszukania |
| `-p`, `--play` | numer utworu z wyników (od 1) |
| `--volume` | głośność 0–100 (domyślnie 70) |

Klucza API nie umieszczaj w repozytorium.

## Architektura

```
core (bez sieci/audio/wątków)  <-  net (cpr + providery)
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

## Zagadnienia C++ z wykładu

Deklaruję cztery zagadnienia (po 0.25 pkt):

| Zagadnienie | Pliki **[TODO: dopisz numery linii]** |
|---|---|
| `std::expected` | `include/jamtui/core/error.hpp`, `src/core/parsing.cpp`, `src/net/`, `src/audio/AudioPlayer.cpp` |
| `std::ranges` / `std::views` | `src/core/track_filter.cpp` |
| `std::variant` + `std::visit` | `include/jamtui/core/player_state.hpp`, `include/jamtui/core/provider.hpp` |
| Koncepty (`concepts`, `requires`) | `include/jamtui/core/provider.hpp` |

Dodatkowo w kodzie: `operator<=>` (`track.hpp`), `std::chrono` (`time_format.hpp`, `Scheduler`), perfect forwarding (`Scheduler::submit`), fold expressions (`requires(MusicProvider<Ps> && ...)`).

## Testy

`tests/` zawiera testy Catch2: parsery JSON (poprawne i uszkodzone dane), kolejka odtwarzania, filtrowanie i sortowanie, `<=>`, formatowanie czasu, `PlayerState`, wybór providera. Testy nie korzystają z sieci ani z dźwięku.

## Źródła muzyki i licencje

- **Jamendo**: utwory na licencjach Creative Commons; API jest darmowe do zastosowań niekomercyjnych. Podawaj wykonawców (aplikacja wyświetla artystę przy każdym utworze).
- **Deezer**: publiczne API wyszukiwania, 30-sekundowe fragmenty. Sprawdź aktualne warunki użycia.

Projekt edukacyjny, niekomercyjny. Aplikacja nie zapisuje pobranych utworów na dysku.

## AI Usage

**[TODO: dostosuj do tego, co faktycznie zrobiłeś/aś]**

- Narzędzie: Claude (Anthropic).
- Do czego użyto: przegląd wymagań projektu i wybór architektury, porównanie źródeł muzyki (API), szkielet repozytorium (`CMakeLists.txt`, warstwa `core`, parsery, providery, `AudioPlayer`, `Scheduler`, tryb konsolowy), testy jednostkowe Catch2, szkic README.
- Co zrobiłem/am samodzielnie: **[TODO: np. kontroler, interfejs FTXUI, testy ręczne, poprawki, przegląd i zrozumienie całego kodu]**.
- Weryfikacja: rdzeń i testy zostały skompilowane i uruchomione (30 przypadków); resztę sprawdziłem/am **[TODO]**.

## Autor

**[TODO: imię i nazwisko, numer albumu]**
