# JamTUI — poprawiony plan projektu (v2)

Stan na 2026-11-23. Wersja v2 poprawia założenia z pierwszego planu, które po sprawdzeniu okazały się błędne albo ryzykowne.

## 1. Co zmieniono i dlaczego

| Pierwszy plan | Problem | Wersja v2 |
|---|---|---|
| Stacje z `/v3.0/radios/` | Dokumentacja Jamendo ostrzega, że link ze `/radios/stream` nie działa. Radio to ciągły strumień, którego nie da się wczytać do bufora jako jednego utworu. | „Stacje” w lewym panelu to presety gatunków: `browse(tag)` → `/v3.0/tracks/?tags=...&order=popularity_week`. |
| Jedno źródło (Jamendo) wymagające klucza | Klucz nie może trafić do publicznego repo, a prowadzący musiałby założyć własny, żeby uruchomić projekt. | Warstwa **providerów**: Jamendo (pełne utwory, klucz) i Deezer (30 s preview, bez klucza). Wybór flagą `--provider`. |
| Boost.Asio tylko jako timer | Użycie wygląda na sztuczne. Asio (sieć) obok cpr (sieć) może też wyglądać jak duplikat. | `Scheduler`: `steady_timer` + `thread_pool` na wyszukiwanie, pobieranie i prefetch. Pewne +0.5 daje `Boost.Program_options`, Asio jest dodatkiem. |
| Testy kompilowały `JamendoClient.cpp` i linkowały cpr | Niezgodne z założeniem testów „w izolacji od sieci”. | Biblioteka `jamtui_core` bez sieci, audio i wątków. Testy linkują tylko ją. |
| Jedna lista plików w `CMakeLists.txt`, `pthread dl` | Duplikacja, tylko Linux. | Osobne targety (`core`, `net`, `audio`, `runtime`), `Threads::Threads`, `${CMAKE_DL_LIBS}`, `Boost::headers`. |
| FTXUI v5.0.0 | Stara wersja. | v6.1.9 (unikaj v6.0.0 i v6.0.1, autor je wycofał). |
| 4 zagadnienia C++ „na sztywno” | `chrono` i `<=>` są najcieńsze. | Deklarowane: `std::expected`, `ranges`, `variant`+`visit`, `concepts`. Dodatkowo w kodzie: `<=>`, `chrono`, perfect forwarding, fold expressions. |

## 2. Źródła muzyki — porównanie

| Źródło | Klucz | Pełne utwory | Uwagi |
|---|---|---|---|
| **Jamendo** | tak (darmowy) | tak, MP3 | Creative Commons, użycie niekomercyjne, pole `audio` = URL strumienia. Wybrane jako główne. |
| **Deezer** (public search) | nie | nie, 30 s | Najprostsze do uruchomienia. Dobre do demo i do testu przejścia na kolejny utwór. Sprawdź aktualne warunki w developers.deezer.com. |
| **Audius** | tak (darmowy) | tak, MP3 | `/tracks/:id/stream` (obsługuje Range), plan darmowy 500 tys. zapytań/mies. Wymaga podawania autorów. Dobry kandydat na trzeciego providera. |
| Internet Archive | nie | tak | Dwa kroki (search → metadata → plik), brak gatunków i popularności. Wygodne tylko do kolekcji archiwalnych. |
| Radio Browser | nie | strumień na żywo | Inna architektura (dekodowanie strumienia, nie bufora z RAM). Poza zakresem. |
| Openverse | opcjonalny | tak | Agreguje m.in. Jamendo, Freesound i Wikimedia Commons. Dodatkowa warstwa bez zysku. |

Decyzja: Jamendo + Deezer. Dodanie Audiusa to jedna nowa klasa spełniająca koncept `MusicProvider`, więc rozbudowa jest tania.

## 3. Architektura

```
            +---------------------------- jamtui (exe) -----------------------------+
            |  main.cpp (Program_options)     src/ui/ (FTXUI)      <- do napisania   |
            +--------------+--------------------+-----------------------+------------+
                           |                    |                       |
              +------------v-----+   +----------v-------+   +-----------v--------+
              |  jamtui_net      |   |  jamtui_audio    |   |  jamtui_runtime    |
              |  cpr + providers |   |  miniaudio (RAM) |   |  Boost.Asio        |
              |  Jamendo, Deezer |   |  AudioPlayer     |   |  timer + pool      |
              +--------+---------+   +---------+--------+   +--------------------+
                       |                       |
              +--------v-----------------------v----------------------------------+
              |  jamtui_app: AppController (stan, kolejka, reguły, bilety)         |
              |  jamtui_core  (bez sieci, audio, wątków)  <- 100% pokryte testami   |
              |  Track(<=>)  Result<T>=std::expected  PlayQueue  filterAndSort      |
              |  PlayerState=std::variant  concept MusicProvider  parsery JSON      |
              +--------------------------------------------------------------------+
```

Zasada zależności: strzałki prowadzą tylko w dół. `core` nic nie wie o cpr, miniaudio ani Asio.

### AppController i UI (gotowe)

`AppController` (`src/app/`) jest mózgiem aplikacji. Zna tylko trzy rzeczy z zewnątrz, przez interfejsy:

| Port | Prawdziwa implementacja | W testach |
|---|---|---|
| `MusicSource` (search / browse / fetchAudio) | `makeMusicSource(AnyProvider)` | trzy lambdy |
| `AudioOutput` (load / play / pause / position / finished) | `AudioPlayer` (miniaudio) | `FakePlayer` |
| `TaskRunner` (post) | `Scheduler` (Boost.Asio `thread_pool`) | wykonanie od razu / ręczne |

Dzięki temu cała logika (wyszukiwanie, kolejka, auto-przejście, powtarzanie, błędy) jest testowana bez dźwięku, sieci i wątków (`tests/test_controller.cpp`).

Zasady działania:

- Wszystkie metody są bezpieczne wątkowo i wracają od razu. Wolna praca (wyszukiwanie, pobieranie) idzie przez `TaskRunner::post`.
- UI czyta stan wyłącznie przez `snapshot()` (kopia: lista wyników, aktualny utwór, pozycja, głośność, `PlayerState`, komunikat).
- Zmiana stanu wywołuje `onChange` poza blokadą. W TUI to jedna linia: `screen.PostEvent(ftxui::Event::Custom)`.
- Bilety (`searchTicket_`, `playTicket_`): nowsze wyszukiwanie lub nowe „odtwórz” unieważnia poprzednie, więc spóźniona odpowiedź nic nie psuje.
- Zadania trzymają tylko `weak_ptr`, więc są nieszkodliwe po zniszczeniu kontrolera.
- Kolejka = lista widoczna w chwili naciśnięcia Enter (po filtrze i sortowaniu).
- `tick()` co 250 ms (`Scheduler::every`) odświeża pasek postępu i uruchamia następny utwór.
- Kolejność tworzenia: `AudioPlayer`, `Scheduler`, kontroler (niszczenie w odwrotnej kolejności jest bezpieczne).

Interfejs FTXUI (`src/ui/MainWindow.*`, gotowy):

- lewy panel: presety gatunków (`controller->browse("jazz")`) i tryb powtarzania (`cycleRepeat`),
- środek: `Input` filtra (`setFilter`) i `Menu` z `snapshot().visible`, Enter → `playVisible(i)`,
- dół: `statusLine(state)`, `Gauge(progressFraction(position, length))`, `formatMmSs`, `Slider` głośności (`setVolume`), przyciski Prev / Play-Pause / Next,
- modal pomocy pod F1, sortowanie pod F7/F8.
- Uwaga: w FTXUI v6 `Input` jest domyślnie wieloliniowy, dlatego oba pola mają `multiline = false` (inaczej Enter dopisuje `\n` do frazy). Skróty klawiszowe są łapane wokół `Modal`, bo otwarty modal dostaje wszystkie zdarzenia.

## 4. Zasady wielowątkowości

1. Wątek UI (FTXUI) nigdy nie czeka na sieć. Czyta tylko kopię danych zrobioną pod mutexem.
2. Callback audio nie blokuje i nie alokuje. Przy końcu utworu tylko ustawia flagę `endReached`.
3. Nie wolno wołać `ma_device_start/stop/init/uninit` z callbacku audio. Zmianę utworu robi wątek timera po zauważeniu `finished()`.
4. `filterAndSort` zwraca kopię. Nie trzymaj `views` na kontenerze, który inny wątek może zmienić.
5. Bufor MP3 (`AudioBytes`, `shared_ptr`) musi żyć dłużej niż dekoder. `AudioPlayer` sam go przechowuje.
6. Metody sterujące `AudioPlayer` wołaj z jednego miejsca naraz (kontroler pod mutexem). `position()`, `length()` i `finished()` są lock-free.

## 5. Mapowanie na checklistę

| Wymaganie | Gdzie |
|---|---|
| Własny projekt, spójna realizacja | cały projekt |
| Zewnętrzna biblioteka dopasowana do domeny (nie testowa) | FTXUI (UI); dodatkowo miniaudio (audio) i cpr (HTTP) |
| Program kompletny i spójny | kontroler i UI gotowe; dodatkowo tryb konsolowy (`--play`, `--queue`, `--cli`) |
| README.md (opis, build, zależności) | `README.md` |
| Pomoc w aplikacji | `--help` (Program_options) + modal F1 |
| Publiczne repo | GitHub/GitLab; klucza API **nie** commituj (`.gitignore`, `--client-id` albo `JAMENDO_CLIENT_ID`) |
| Deklaracja użycia AI | `README.md` → „AI Usage” |
| +0.5 testy | `tests/` (Catch2 v3, 57 przypadków, w tym kontroler na atrapach) |
| +0.5 Boost | `Boost.Program_options` (main) i `Boost.Asio` (Scheduler) |
| +1.0 zagadnienia C++ | tabela w pkt 6 |
| Więcej niż 1 plik źródłowy, struktura | katalogi `core/`, `net/`, `audio/`, `runtime/` |
| Jakość kodu (RAII, const-correctness, CMake) | pimpl + RAII w `AudioPlayer`, `Scheduler` (jthread), targety CMake, brak surowego `new/delete` |

## 6. Zagadnienia C++ (4 deklarowane + dodatki)

| # | Zagadnienie | Gdzie |
|---|---|---|
| ✅ 1 | `std::expected` | `core/error.hpp` (`Result<T>`), `core/parsing.cpp`, `net/*`, `audio/AudioPlayer` |
| ✅ 2 | `std::ranges` / `std::views` | `src/core/track_filter.cpp` (`views::filter`, `ranges::stable_sort` z projekcjami, `ranges::search`) |
| ✅ 3 | `std::variant` + `std::visit` | `core/player_state.hpp` (`PlayerState`, `statusLine`), `core/provider.hpp` (wybór providera w czasie działania) |
| ✅ 4 | Koncepty | `core/provider.hpp` (`concept MusicProvider`, `requires`) |
| + | `operator<=>` | `core/track.hpp` |
| + | `std::chrono` | `core/track.hpp`, `core/time_format.hpp`, `runtime/Scheduler` |
| + | perfect forwarding | `Scheduler::submit` |
| + | fold expressions, variadic templates | `requires(MusicProvider<Ps> && ...)`, `Overloaded` |

W README zadeklaruj cztery oznaczone ✅, a pozostałe wymień jako „dodatkowo”. Dopisz tam numery linii po ukończeniu kodu.

## 7. Kolejność prac

1. Zbuduj i uruchom testy rdzenia (`-DJAMTUI_BUILD_APP=OFF`).
2. Zbuduj aplikację i sprawdź tryb konsolowy: `jamtui --provider deezer --search "daft punk" --play 1`. To pionowy przekrój: sieć → bufor → dekoder → dźwięk.
3. Sprawdź Jamendo z własnym kluczem: `--provider jamendo --client-id ... --search jazz --play 1`.
4. ~~`AppController`~~ gotowy. Sprawdź go na żywo: `jamtui --provider deezer --search "daft punk" --queue`.
5. ~~UI w FTXUI (`src/ui/MainWindow.*`) i modal pomocy~~ gotowe.
6. ~~Dodatki: prefetch następnego utworu, tryb powtarzania, przewijanie~~ gotowe (Ctrl+←/→, długość fragmentu Deezera na liście).
7. README: ~~zrzut ekranu (tekstowy)~~, ~~numery linii dla zagadnień C++~~, sekcja „AI Usage” i autor (do uzupełnienia).

## 8. Lista kontrolna przed prezentacją

- [ ] Dźwięk działa na komputerze, na którym prezentujesz (nie tylko w WSL/VM).
- [ ] Masz plan B bez sieci: nagrany film z działania.
- [ ] `git clone` + build na czystym katalogu działa według README.
- [ ] W historii gita nie ma `client_id` (`git log -p | grep -i client`).
- [ ] README wymienia wymaganą wersję kompilatora (GCC ≥ 13 sprawdzone, `std::expected` wymaga GCC ≥ 12).
- [ ] Rozumiesz każdy plik na tyle, żeby go wyjaśnić, zwłaszcza wątki i `AudioPlayer`.
