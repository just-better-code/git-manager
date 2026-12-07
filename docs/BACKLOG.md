# Вхідні репорти

## B124 — Службові refs Pull у звичайному графі

- **Реалізовано в 0.9.25, передано для особистої перевірки.** Після очищення користувацького stash граф All Branches показував приватний `refs/git-manager/pull-stash/...` та його index/untracked parents. `Repository::refs()` і `Commit::refs()` тепер виключають приватний namespace зі звичайної історії та badges. Не приховувати ancestry через revwalk hide: спільні реальні коміти залишаються доступними через гілки й теги. `lookupRef()` та ReflogRecovery зберігають доступ до резервних refs.
- Запис фази conflicts архівується лише для чистої оригінальної гілки з тим самим upstream і HEAD == upstream, якщо точний stash OID відсутній у stash list та немає активної операції. JSON перейменовується без перезапису, anchor лишається; dirty/unmerged, зміна branch/upstream, локальний ahead, saved-фаза й наявний stash не архівуються. Старий stash не застосовується. Помилка архівування показується діалогом.
- CommitPublication пройшов, граф і badges перевірено в Main/History зі screenshots. OperationErrors **60 pass**, включно з дев’ятьма новими recovery conditions, без skips; початкову помилку підготовки unmerged fixture виправлено перед фінальним прогоном. Ubuntu 24.04 / Qt 6.4 DEB: actual APT install та X11 startup, host verifier із upgrade simulation **0.9.24 → 0.9.25** пройшли. Пакет `build/packages/git-manager_0.9.25_amd64.deb`, SHA-256 `16f0b3da81d89cc1aef900c695ebc8d6f0cd60e624dc3dbfa89cde5f52d0519c`; докази — `build/verification/b124/`.
- Додатковий прямий запит: тимчасово залишити лише Ubuntu x64 builds у CI. Зміна вже на main (`da7a6479`), інші reusable workflows збережено, автопублікація повного релізу вимкнена. Actionlint та 10 release-contract tests пройшли. Run [47838453712](https://github.com/just-better-code/git-manager/actions/runs/47838453712) містить лише Ubuntu x64 package job і release-contract, але GitHub не стартував runners через account payments/spending limit; це не збірочна відмова коду.

## B123 — Pull без зайвого блокування merge-історією

- **Реалізовано в 0.9.24, передано для особистої перевірки.** Pull показував Divergent upstream history через merge-коміти в діапазоні, хоча фактичних конфліктів не виявлено. За останнім уточненням користувача діалог має одну основну кнопку **Synchronize Anyway**: продовжити налаштований Pull або зіставлену rewrite-синхронізацію без наступних підтверджень. Самі merge-коміти не подаються як конфлікти.
- Незакомічені зміни автоматично зберігаються в stash до Pull і відновлюються зі staged/working станом після успіху. Pull використовує стандартне повідомлення merge-коміту; самостійний Merge зберігає налаштований редактор. Stale guards, recovery refs, conflict/recovery dialogs та зупинка Push у stash/rewrite сценаріях залишені.
- Ubuntu 24.04 / Qt 6.4: PullRebase **17 pass**, OperationErrors **51 pass**, без відмов і пропусків. Перевірено справжній клік кнопки, merge parents/content, rewrite recovery, staged/working/untracked bytes, conflict Continue/Abort і reopen. DEB `build/packages/git-manager_0.9.24_amd64.deb`: host verifier із upgrade simulation **0.9.23 → 0.9.24**, фактичне APT install та X11 startup у чистій Ubuntu 24.04 пройшли. SHA-256 `e56ac9f96108162e58a2042085051cea08f602447d34d8c9186411dac78588f7`; докази — `build/verification/b123/`.

## B122 — Повноцінний Conflict Solver

- **Реалізовано в 0.9.23, передано для особистої перевірки.** Новий референс користувача `.reference/cr.png` передбачає повний контекст файлів Left / Working Result / Right замість показу лише активного блока в альтернативних панелях. Використано наявний Git Manager стиль, TextEditor, DiffConnections та безпечний ConflictSolverState без копіювання оформлення стороннього інтерфейсу.
- Зв'язки source↔result та синхронна прокрутка за correspondence без штучних порожніх рядків; окремі переходи між конфліктами та звичайними відмінностями, вибір окремого блока Left/Right/Both у двох порядках, editable Result, Undo/Redo, повний Base та альтернативні компонування. Зберегти точні bytes, Save Working без staging, Save and Mark Resolved із перевірками stale HEAD/Index/Working, відсутні/binary версії.
- Реалізацію розділено між моделлю порівняння, Qt UI та regression fixtures; центральна збірка після freeze. Не змінювати перевірений CI commit 0.9.22 до завершення його матриці.
- Ubuntu 24.04 / Qt 6.4: ConflictSolver 37 cases, Workspace 5 cases, X11 3 cases — без відмов і пропусків; додатково перевірено кліки обох напрямних кнопок, LF/CRLF та Undo. Переглянуто чотири компонування й X11 screenshot. DEB amd64 і AppImage x86_64 0.9.23 перевірено на чистій Ubuntu 24.04; фактичне встановлення DEB, запуск обох форматів та Git Flow 2.1.0 пройшли. Артефакти в `build/packages/`, докази в `build/verification/b122/`.

## B121 — Багатоплатформне пакування

- **Реалізовано у 0.9.21–0.9.22; очікує підтвердження повної нативної матриці CI.** За прямою вказівкою користувача додано DEB, RPM, AppImage для Linux x86-64/ARM64 та DMG для macOS Intel/Apple Silicon. Окремого DNF-репозиторію й платного Developer ID не налаштовано.
- Усі вісім пакунків мають одну версію застосунку та вбудований Git Flow. Release contract вимагає повний набір артефактів, архітектури й SHA-256; на кожній платформі CI перевіряє фактичний запуск перед upload.
- Попередні CI-відмови BranchNaming, MergeTarget, GitFlowRemoteStart та RemoteActions виправлено цільово; перевірки Git-стану не вилучено. Нативне збирання і startup на нових платформах не вважати доведеними до результатів CI.
- Перший CI-run виявив несумісність Qt 6.8/6.10: deprecated UTC overload у ReflogRecovery та неперевірені QFile::open у post-hook snapshot. Виправлено без вимкнення -Werror; після створеного коміту помилка читання повідомляється як warning, а наявний ізольований Index зберігається.
- Локальний build із Qt 6.10.2 та всі сім цільових CTest suites пройшли (два повторено з дозволом loopback TCP). Контракти релізів — 10/10. На контрольному бінарному наборі 0.9.20 перевірено новий AppImage у контейнері без Qt та фактичне Fedora DNF install/X11 startup; це перевірка механізмів пакування, не доказ готовності 0.9.21. ARM Ubuntu CI пройшов 46/47 suites, але GitFlowRemoteStart впав; оновлено транзакційне переключення topic/operation та стабільну модель branch combo, додано CI backtrace на випадок повторення. Потрібен повторний нативний запуск.
- Другий нативний CI (5c3e687e) підтвердив збірку й DNF install/X11 startup Fedora 43 на обох архітектурах. Виявлені Clang-only warnings у ReferenceView/SideBar виправлено без вимкнення -Werror. Причину падіння GitFlowRemoteStart відтворено на Qt 6.4.2 x64: GDB та Valgrind вказали на пошкодження пам'яті у QFormLayout::setGeometry при повторних змінах видимості рядків. Збережено двоколонкові label/field rows з QGridLayout; 5 повторів GitFlowRemoteStart по 7 cases та 13 cases FlowFinishOptions пройшли у чистому Ubuntu 24.04. Потрібне підтвердження остаточного коміту на всіх нативних CI jobs.
- `ecf854cc`: локально передано 0.9.21 DEB amd64 і AppImage x86_64, обидва перевірено на Ubuntu 24.04 (AppImage без системного Qt); DEB upgrade simulation 0.9.20 → 0.9.21 на Ubuntu 26.04 пройшла. CI 47682452812 підтвердив Fedora RPM обох native архітектур; файли завантажено та звірено за SHA-256. macOS ARM64 дійшов до успішного link застосунку й зупинився на порядку аргументів Apple `lipo`; виклик виправлено в package/verifier. Не оголошувати DMG перевіреним до mount/copy/startup.
- CI 47682452812 підтвердив 47/47 основних CTest suites на обох архітектурах Ubuntu; Workspace впав у двох перспективах через відкриття stale Working diff після вибору історичного коміту. Заборонено double-click редактора під час loading inventory, тест очікує фактичну historical scope і перевіряє відсутність stale editor. Цільові Workspace slots пройшли у Qt 6.4.2. Оскільки змінено поведінку після передачі 0.9.21, наступний пакет має 0.9.22.
- CI 47684215105 для 0.9.22 підтвердив обидві Ubuntu, Fedora та Apple Silicon. На Intel macOS `macdeployqt` відмовив через непідписаний вкладений Go helper; `9e448207` підписує Git Flow перед deployment. Повторна матриця — 47686046815.
- CI 47686046815 підтвердив усі Linux-пакунки та Apple Silicon DMG; Intel успішно зібрав застосунок, але DNS відмовив під час завантаження Git Flow до deployment. Додано обмежені повторні спроби мережевого завантаження та перенесено підготовку engine перед компіляцією macOS. Intel DMG ще не підтверджено.
- CI 47689184052 для 0.9.23 підтвердив усі Linux-пакунки й Apple Silicon DMG. Intel досяг повного deployment, але `codesign` головного Mach-O обробив весь app bundle раніше від непідписаного `gittyup-relauncher`. Qt 6.8.3 не виконує codesign за замовчуванням. Виправлено порядок: усі зміни RPATH → вкладений Mach-O → framework bundles → app bundle → strict deep verify. Синтаксис і порядок перевірено на локальній shell-фікстурі, native Intel DMG потребує CI.
- CI 47693615278 підтвердив Intel DMG (native mount/copy/signature/linkage/Cocoa startup) та всі інші jobs, окрім Ubuntu ARM64. Вісім форматів/архітектур 0.9.23 вже підтверджено окремими нативними jobs; SHA-256 завантажених пакунків звірено. ARM64 цього разу виявив гонку у `SelectiveStash`: refs/stash стає видимим до завершення native cleanup, а fixture виконував fatal read всередині QTRY. Тест тепер очікує завершення worker і строго звіряє Working, Index, HEAD, stash blobs та відсутність lock; аналогічне очікування Apply/Pop виправлено. Production не змінено. Ubuntu 24.04 / Qt 6.4 x64 — 35 cases пройшли, 15 повторів по 5 cases без помилок чи пропусків. Потрібне фінальне підтвердження єдиної CI матриці.

## B120 — Clean Working Tree та Garbage Collector

- **Відкрито.** Референс Local `Screenshot_20261022_111226.png` містить Clean Working Tree та Run Garbage Collector. У `RepoView::clean()` є видалення явно вибраних untracked-файлів, але немає окремої операції очищення всього дерева з попереднім переглядом; у `MenuBar.cpp` немає GC-команди.
- Додати окремі дії з явним переліком кандидатів і підтвердженням перед очищенням; не видаляти tracked-файли, сторонні репозиторії чи реальні локальні зміни. GC запускати як штатну Git-операцію без агресивного примусового prune за замовчуванням.

## B119 — Розширені операції Local і Git Flow

- **Відкрито.** Reset Advanced у `ReferenceView.cpp` викликає той самий handler і `ResetDialog`, що й Reset; окремих розширених параметрів немає. Не дублювати вже підтримані Soft/Mixed/Hard — додати змістовний розширений режим.
- У `GitFlow::Options` та `GitFlowDialog.cpp` є configured/merge/rebase/squash і FF-параметри. Вбудований git-flow-next 2.1.0 також підтримує `--force` і `--force-delete` для Finish, які UI не надає. Додати явні розширені опції з попередженням і збереженням recovery; не додавати автоматичний force або примусове видалення dirty worktree. Вибір конкретних низькорівневих Git merge strategies не підтримується CLI цього engine, тому окремою задачею його не вважати.

## B118 — Спеціальні файлові стани в Local

- **Відкрито.** `git::SelectiveStash` відхиляє gitlink та index entries з Assume Unchanged/Skip Worktree; `WorkingFileOperations.cpp` відхиляє symlink/submodule та ці index flags у файлових операціях.
- Розширити підтримку там, де це безпечно: зберегти типи entries, staged/working state та index flags; для підмодулів не змішувати стан вкладеного репозиторію зі станом батьківського. Перенесення симлінка має працювати з самим link, не його target; EOL застосовувати лише до звичайного текстового файла.

## B117 — Перенесення історичних змін у складні локальні стани

- **Відкрито.** `HistoricalChanges.cpp` до початку операції явно відхиляє staged/working changes вибраних tracked targets, directory/file replacements, gitlinks і вкладені репозиторії. Чисті selected targets та unrelated dirty state вже підтримані в B114.
- Додати безпечне перенесення поверх локальних правок із можливістю розв'язання конфліктів та точним відновленням власного Index/Working на Abort. Окремо підтримати D/F transitions і gitlink deltas без перезапису стороннього вмісту; не обходити collision guards.

## B116 — Розширений Interactive Rebase зі збереженням merge-топології

- **Відкрито.** `InteractiveRebaseDialog::updateControls()` вимикає reorder/drag для всього preserve mode; у merge-row доступні Pick/Reword/Edit, але немає Split або merge→parent Squash. Звичайний Squash/Fixup, Modify/Reword merge, ordinary child→merge Squash та generic base/onto вже реалізовані.
- Підтримати допустимі перестановки в межах topology boundaries, розширені дії над merge-комітами без неявного flatten і з явним відображенням зміни батьків. Додати відсутні autosquash/coalesce shortcuts для чинного native rebase плану. Неможливі перетворення відхиляти до зміни Git-стану.

## B115 — Вкладені групи репозиторіїв та їх порядок

- **Відкрито.** `RepositoryGroups::Group` містить лише id/name/paths; модель і API не мають parent group чи переміщення самих груп. Drag membership і плоскі групи вже працюють.
- Додати вкладені групи, їх перевпорядкування та переміщення з міграцією поточних settings; зберегти наскрізний пошук, normalized-path selection і settings-only семантику без переміщення фізичних репозиторіїв.

Функціональні залишки актуалізовані 2026-12-06 за вихідним кодом і локальними референсами. B114 та попередні доставлені сценарії не відкривати повторно заради непроведених перевірок. Discover і локалізація виключені, Subtree Reset відкладено. Ручні огляди, продуктивність без конкретного репорту, реальні credentials та CI не є окремими задачами цього беклогу.

**Історія виконаних репортів:** записи нижче описують стан на момент виконання, а не поточні відкриті задачі.

## B114 — Довести відкриті сценарії після 0.9.19

- Уточнення користувача: чи вже досягнуто стану не гірше SmartGit. Відповідь — ні; доставка 0.9.19 не закриває початковий запит.
- Одразу відновлено виконавців для generic Rebase --onto / збереження merge topology, перенесення змін окремих історичних файлів і mixed ordinary/mainline batch. Паралельно проводиться перевірка щоденних сценаріїв та відповідності офіційним описам SmartGit.
- Області змін розділені; головний агент інтегрує та централізовано збирає після freeze. Git-мутації — лише у temporary fixtures. Наступна передана збірка має нову patch-версію.
- Додатковий аудит знайшов щоденні прогалини: partial conflict result неможливо Save/reopen; standalone Apply/Pop синхронно блокує GUI й не пропонує безпечний Working-only retry; клік іншої файлової pane під час loading може зберегти старий selection у двох panes; name filter не знаходить known files, приховані state filters. Виконавців цих виправлень запущено одразу.
- Доставлено **0.9.20**, `build/packages/git-manager_0.9.20_amd64.deb`, SHA-256 `0c291d788417962cef7f1999fc2844a3f650f6be61224f7a22a17f1c525057ae`. Пакет передано до фінального оновлення документації.
- Усі перелічені daily gaps виправлено: Save Working/Ctrl+S без resolved staging; async exact-OID Apply/Pop із unchanged-proof Working-only fallback і збереженим stash; взаємовиключний loading selection; name filter поверх state visibility зі збереженням реальної stageability. Історія: generic base/onto, native preserved merge Modify/Reword, ordinary child→merge Squash без topology barriers, reviewed selected-file delta з durable Complete/Abort, mixed parent2 replay segments та empty-Revert Skip.
- Під час перевірок знайдено й виправлено спільний UI teardown crash і buffered-write failure у Qt 6.4. Усі src QSaveFile flows переведені на checked AtomicSaveFile; Working/Index/recovery не підміняються partial bytes при failed flush. Legacy editor/hunk saves також зберігають draft і показують помилки замість success.
- Фінальний прогін **28/28 CTest suites**, 0 failures/skips усередині Qt cases; Workspace **29 pass**, X11 Workspace **6 pass** і partial Conflict Solver **4 pass**. Фактичний APT install із залежностями та X11 startup на чистому Ubuntu 24.04 і host Ubuntu 26.04 package verifier із upgrade simulation **18 → 20** пройшли. Докази — `build/verification/b114/`. Source/screenshot review проведено; повний upstream набір не повторювався.
- Доставлений функціональний обсяг B114 завершено; актуальні обмеження розширених операцій перенесені до B116–B117. Збереження merge-топології понад можливості еталона є окремим розширенням, а не невиконаною обіцянкою B114.

## B113 — Системна перевірка повноти та якості проти SmartGit

- Пряме уточнення користувача 2026-12-02: завершення має охоплювати функціональність еталона й самостійно знайдені прогалини, а не тільки сьогоднішні приклади.
- Одразу запущено окремі аудити щоденних Git-команд, історії/rebase, файлів/stash/diff і навігації/налаштувань. Джерела — актуальний код, тести, inventory референсів і за потреби офіційна документація SmartGit; наявність команди на screenshot не доводить її поведінку.
- Підтверджені прогалини: Stash недоступний для untracked-only; full stash блокується changed symlink; помилки Index write/Remove/config/upstream не перевіряються; Commit обходить hooks; історично видалена картинка підміняється сьогоднішнім Working; пошук не керує активним Unified renderer; relative CLI path і disabled hotkeys не зберігають очікувану поведінку. Окремих Worktrees manager, batch Cherry-pick/Revert та Reword merge-коміту бракує.
- Після доставки 0.9.18 одразу запущено виконавців усіх цих областей. Наступна збірка 0.9.19; збірка та перевірки централізовані після source freeze.
- Повторний перегляд History (`104710`) також виявив відсутність доступного GUI відновлення комітів із reflog (референс має Recyclable Commits). Окремому виконавцю одразу передано read-only browser із відновленням через нову гілку, без reset/checkout і зміни Index/Working.
- Доставлено **0.9.19**: свіжі транзакції повного/partial Index, checked writes, symlink/untracked stash, асинхронний Commit/Amend із hooks та recovery, active-renderer search/navigation, історичні картинки, hotkeys/CLI paths; Worktrees manager, Reflog/Recover Commits, native batch Cherry-pick/Revert та merge Reword. Hook notes/selected-tree identity, orphan recovery ownership, no-commit repeated conflicts і поточний Skip scope також виправлені до доставки.
- Пакет `build/packages/git-manager_0.9.19_amd64.deb`, SHA-256 `c252ebc360f7f0e0efd4c37c73bb00082c4dc00c23054bb4fb18af6f420bf5e4`. Фактичне встановлення із залежностями й X11 startup у чистому Ubuntu 24.04 та isolated host verifier із upgrade simulation 18 → 19 пройшли.
- 35 вибраних CTest suites пройшли у своїх останніх запусках: початкові 34/35 та виправлений пов'язаний NativeReplay run 4/4. Workspace 25 pass; додатковий X11 пошук/large diff 4 pass; без skips. Докази — `build/verification/b113/`. Нових commit/push не було через недоступність Git metadata; старий успішний GitHub run не є перевіркою цих змін.
- Залишок: generic Rebase --onto, selected historical-file Cherry-pick, mixed ordinary/mainline > 1 batch, merge-preserving Modify/Squash, реальні SSH/HTTPS та особиста перевірка. Загальна відповідність SmartGit ще не оголошена завершеною.

## Доставка B103–B112 — 0.9.18

- Користувачеві передано `build/packages/git-manager_0.9.18_amd64.deb`, SHA-256 `0c975655d6f687519c3fc9cf866dd3ff315c6f619135e245e8861daab9e9d133`.
- Перевірено встановлення з залежностями й запуск X11 у чистому Ubuntu 24.04; окремий package verifier пройшов runtime/launcher/engine/startup та APT simulation на Ubuntu 26.04. Збірка використовує сумісну базу Qt 6.4, а не бібліотеки хоста Qt 6.10.
- У фінальному стані пройшли 16 цільових suites після виправлення знайдених відмов; Workspace — 23 Qt cases без skips. Докази: `build/verification/b103/final-actions.xml`, `clipboard-final.xml`, `workspace-final.txt`, `mint-install.log`, `package-verification.log`. Повний upstream набір не повторювався. Особисте схвалення очікується; аудит B113 триває.

## B112 — Стандартні клавіші та команди за контекстом

- Вимога користувача 2026-12-02: базові Ctrl+C, Delete, F2 та інші очевидні команди мають працювати без окремого запиту для кожної кнопки.
- Виконавець перевіряє списки файлів, гілок/stash, репозиторіїв та історію; клавіші викликають відповідні чинні дії меню за активною панеллю, текстові редактори зберігають штатне редагування. Видалення має чинне підтвердження та захист даних.

## B111 — Один екземпляр і активація наявного вікна

- Вимога користувача 2026-12-02: повторний запуск не повинен відкривати другий процес/вікно; треба активувати вже відкрите вікно.
- Виконавця запущено одразу. Повторний запуск із шляхом до репозиторію передає запит чинному екземпляру; незалежні тестові профілі й штатні CLI-сценарії не змішуються.

## B110 — Застосунок не запускається на Linux Mint

- Репорт користувача 2026-12-02: на Linux Mint запуск зупиняється через відсутні бібліотеки. Версія дистрибутива, точні SONAME/версії символів і спосіб встановлення уточнюються.
- Виконавець одразу перевіряє вимоги чинного `.deb`, мінімальну підтримувану систему та реальний спосіб побудови сумісного пакета. Успішний запуск на машині розробки не доводить сумісність із Mint.

## B109 — Стабільні панелі й staging під час Commit та refresh

- Репорт користувача 2026-12-02: після вибору файлів і натискання Commit стрибають панелі; нові зовнішні зміни під час підготовки коміту спричиняють нестабільне відображення staged state.
- Виконавець перевіряє реальний Commit і фонові оновлення: геометрія, selection, staged/unstaged membership, exact Index bytes, чернетка й склад майбутнього коміту мають зберігатися; нові Working edits показуються окремо без зміни вже підготовленого вмісту.
- Цільові fixtures Main/History, централізована збірка після freeze.

## B108 — Різні іконки типів файлових змін

- Репорт користувача 2026-12-02: однакові жовті документи не допомагають розрізняти змінені, додані, видалені та конфліктні файли.
- Виконавець додає різні форми/позначки за типом зміни, включно з конфліктом і перейменуванням; staging лишається окремим станом. Командні іконки та іконка застосунку не змінюються.
- Перевірка у списках Main, History й Commit, на поточній палітрі та при selection; збірка централізована після freeze.

## B104–B105 — Зрозуміле вирішення конфліктів і надійний іменований stash

- Уточнення користувача 2026-12-02: Conflict Solver не пояснює, що конфліктує з чим, і не дає легко обрати потрібний варіант. Потрібні зрозумілі джерела, вибір сторін окремих блоків, видимий результат і зрозуміле завершення операції.
- Повторний репорт: stash спрацьовує нестабільно, немає очевидного способу задати опис. Окремий виконавець перевіряє справжню кнопку, створення з описом, склад збережених змін, Apply/Pop і повідомлення про відмову.
- Виконавців запущено одразу; реальні зміни Git перевіряються лише на тимчасових репозиторіях. Збірка й доставка централізовані після freeze.

## B106–B107 — Stash → Pull / Reword → відновлення правок

- Уточнення користувача 2026-12-02: під час Pull із власними змінами потрібна явна дія Stash → Pull → Apply; stash має бути надійним.
- Для зміни повідомлення локального коміту за наявності правок потрібен аналогічний зрозумілий сценарій замість великого тексту відмови.
- Виконавці реалізують збереження точного stash, відновлення Index/Working після успіху, збереження recovery після відмови чи конфлікту та зрозумілі кнопки. Автоматичний Push не виконується.

## B103 — Завершити щоденні сценарії та прибрати глухі кути

- Вимога користувача 2026-12-02: довести продукт до зручності SmartGit; усунути незрозумілі помилки без швидкого рішення, непрацюючі кнопки й незавершені переходи між операціями.
- Розпочато аудит і виправлення окремими виконавцями: пояснення та дії у помилках; робочі Git-команди й recovery; доступність кнопок та оновлення стану. Головний агент перевіряє результати й централізовано збирає/перевіряє пакет після freeze.
- Конкретні приклади останніх збоїв уточнюються паралельно з незалежним аудитом. Приймання — встановлюваний `.deb`, перевірені щоденні сценарії та особиста перевірка користувачем.

## B097–B102 — Worktree Delete, viewport diff, tracking/Push, закриття помилок і Pull після rebase

- Нові репорти користувача 2026-11-17; реалізацію розпочато окремими виконавцями, збірка централізована після freeze.
- B097: Delete Branch перевіряє зайнятість worktree, показує шлях і пропонує явне видалення linked worktree та гілки; dirty removal — лише з окремим force-підтвердженням.
- B098: поява сторонніх changed files не скидає позицію поточного diff.
- B099/B102: нова гілка не успадковує базовий upstream; перший Push публікує однойменну гілку з tracking після успіху. Для вже налаштованої різнойменної цілі — явний вибір.
- B100: видиме Close, Escape та хрестик у діалогах помилок, включно з Fetch/Push та modal parenting.
- B101: Pull розпізнає patch-equivalent історію після серверного rebase й пропонує явну синхронізацію без merge зі збереженням унікальних комітів і recovery.
- Цільовий пакет — 0.9.17. Особисте схвалення після доставки очікується.
- Доставлено `build/packages/git-manager_0.9.17_amd64.deb`, SHA-256 `5ca8ac300225fe7f3cca3a7862905ff4664e00b82715f4714e82a7e61ca40c3c`. Package verifier пройшов launcher/runtime/engine/startup та APT upgrade simulation 0.9.16 → 0.9.17. Код зафіксовано в `feeca65f`.
- Цільові GitFlow, SideBySideDiff, InteractiveRebase, BranchTracking, LogErrorDialogs пройшли; після інтеграційних виправлень RemoteActions, PushWorkflow та PullRebase також пройшли без failures. Workspace viewport Main/History — 4 pass, без skips; screenshots `build/verification/b097/refresh-viewport-{main,history}.png` переглянуті. Виявлені стартовий invalid-diff crash та regression звичайного divergent Pull виправлено до пакування; Push fixtures усунули autofetch race і припущення про server hooks у local transport.
- Межі: rewritten-history пропозиція консервативна для лінійних unambiguous patches; merge/shallow/repeated patches потребують явної інтеграції. Синхронізація не викликає завершальний auto-Push у Sync. Locked/main/current/pending worktree не видаляються; force в іншому linked worktree потребує окремого підтвердження втрати файлів.
- GitHub Actions для `feeca65f`: [44112121220](https://github.com/just-better-code/git-manager/actions/runs/44112121220) — success. Особиста перевірка користувачем залишається відкритою.

## B096 — Центральна смуга повнорозмірного diff як у головному вікні

- Уточнення користувача 2026-11-13: роздільник у новому diff-вікні має бути таким самим, як у diff головного вікна, а не звичайним поділом двох редакторів.
- Виконавець запускається одразу: спільна центральна смуга зі зв'язками між блоками, однакова геометрія/палітра, оновлення під час редагування й прокрутки; збереження Working/Undo та нерухомого центру. Центральна збірка й пакет після freeze.
- Доставлено `build/packages/git-manager_0.9.16_amd64.deb`, SHA-256 `4a5e34ca7d1b5f32c8241e1083896fe8928b4bd631f259e91e3be3adc098ee48`. Main і DiffWindow використовують спільний DiffConnections painter: fixed 44 px, curved yellow replacement / green addition / red deletion, рівні половини та ArrowCursor. Native координати переводяться через спільного ancestor; scroll/resize/show/Undo синхронізовані. Marker updates не запускають новий text diff: Scintilla NotifyChange також спрацьовує на ChangeMarker, тому вони guarded через mApplying. Workspace **6 pass**, SideBySideDiff пройшов без skips: actual double-click Main/History, pixel correspondence/EOF/scroll/resize/Undo, нерухомий центр, exact bytes і B095 Save/close/stale. Скориговані screenshots `build/verification/b096/b096-diff-window-{main,history}.png` переглянуті. Package verifier пройшов launcher/engine/runtime/startup/APT simulation. CI доповнений новим UI slot; останній опублікований run `42060390691` успішний, ці зміни перевірені локально. Особисте схвалення очікується.

## B095 — Повнорозмірний diff із редагуванням за подвійним кліком

- Уточнення користувача 2026-11-13: редагування потрібне в окремому повнорозмірному diff файла, що відкривається подвійним кліком у списку змін. Inline-реалізація B093 не відповідає потрібному сценарію.
- Виконавець запускається одразу: actual double-click у Main/History → розгорнуте вікно порівняння → редагування Working / Save, захист зовнішніх змін і закриття незбереженої чернетки. Збірка та доставка пакета централізовані після freeze.
- Доставлено `build/packages/git-manager_0.9.15_amd64.deb`, SHA-256 `6e352f5d0249e925ccb33ddc42a2a87a4d78667d48fdcafa310a67731689eb78`. Double-click відкриває окреме maximized DiffWindow, Working одразу editable, Save/Ctrl+S, Reload, live line highlights/Undo/навігація/linked scrolling. Старий inline UI прибрано. Staged default — HEAD→Working; HEAD→Index та historical diff read-only. Workspace **5 pass**: actual double-click у Main/History, точні BOM/CRLF/EOF bytes, stale refusal, dirty close/Reload Cancel/Discard, owner close, Ctrl+S, незмінний Index, staged rename після сильних Working edits та історичні blobs. RenameTracking, SideBySideDiff і ConflictSolver пройшли без skips. Скриншоти `build/verification/b095/diff-window-{main,history}.png` переглянуті; package verifier пройшов launcher/engine/runtime/startup/APT simulation. CI замінив inline slot на double-click regression; останній опублікований Actions run `42060390691` успішний, поточні зміни перевірені локально. Особисте схвалення очікується.

## B093–B094 — Редагування в diff і відстеження перейменувань

- Репорт користувача 2026-11-13: дозволити редагування змінених файлів безпосередньо з diff; визначати перейменування замість незалежних видалень/додавань.
- Окремі виконавці: редагування Working із захистом чернеток/зовнішніх змін; rename detection та правильні Stage/Unstage/Discard для обох шляхів. Цільові перевірки на тимчасових репозиторіях, централізована збірка й пакет після freeze.
- Доставлено `build/packages/git-manager_0.9.14_amd64.deb`, SHA-256 `3bebc3bcbe55f9351e72da3ddc3cdbf9f873a31133c67656e66ea8140241be84`. Inline Edit Working Tree / Save / Cancel Editing доступні для робочого порівняння в Main/History; BOM/CRLF/EOF, Enter, Undo, refresh/selection/close і stale save перевірені. Rename до staging та в історії має один old→new запис, пошук за обома іменами, paired Stage/Unstage/Discard зі збереженням стороннього staging/Working. RenameTracking **6 pass**, SideBySideDiff **48 pass**, Workspace **5 pass**; DiscardSelection та IndexEditorState пройшли, без skips. Main/History screenshots переглянуті; package verifier перевірив launcher/engine/runtime/startup та APT simulation. CI доповнений новими сценаріями; останній опублікований run `42060390691` успішний, ці зміни перевірені локально. Особисте схвалення користувача очікується.

## B092 — Не встановлюється переданий пакет

- Репорт користувача 2026-11-11: пакет не встановлюється, тексту помилки немає. Уточнюється, на якому кроці зупиняється відкриття/встановлення.
- Read-only перевірка: встановлено 0.9.11; APT simulation дозволяє оновлення до локальної 0.9.13 без нових залежностей і видалень. Діагностика способу відкриття .deb та перевірка пакета тривають; виконавець перевіряє шлях доставки.
- Повторний package verifier пройшов: 0.9.13 запускається, engine 2.1.0, launcher/runtime та APT simulation коректні; SHA-256 збігається з B091. Виконавець перевірив MIME фактичного файла та встановлені Discover/PackageKit: явної несправності association немає, запуск інсталятора не перевірено. Повторно передано пряме посилання на пакет і команду `sudo apt install` з абсолютним шляхом. Причина користувацького збою й фактичне встановлення ще не підтверджені; код і пакет не змінювалися.

## B091 — Кнопка Stash у помилці заблокованого Merge

- Репорт користувача 2026-11-11: Merge відмовляє через незакомічену правку, а діалог лише радить stash текстом. Потрібна явна кнопка збереження змін у stash у цьому діалозі.
- Виконавця запущено одразу; штатний stash, без автоматичного Merge/Push. Цільова перевірка збереження Index/Working у stash на тимчасовому репозиторії, центральна збірка й доставка пакета після freeze.
- Повторний репорт у цій сесії: не працює закриття діалогу. Окремий виконавець знайшов RepoView-specific шлях із OK та ActionRole без escape button, якого попередній B088 regression не перевіряв. Додано Close, явний escape button і modal parenting; перевірити клік Close, Escape та window close в обох перспективах.
- Доставлено `build/packages/git-manager_0.9.13_amd64.deb`, SHA-256 `8a4a33c9acca4fb15c91101b80e2a88314f80da79e5f278a5b6d47e45ac9803f`. OperationErrors **24 pass**, LogErrorDialogs **20 pass**, без failures/skips: actual Stash click, окремі Working/Index bytes із CRLF після Apply --index, незмінні HEAD/untracked, Close/Escape/window close над MergeDialog у Main/History. Screenshots `build/verification/b091/merge-stash-{main,history}.png` переглянуті. Package verifier перевірив launcher, engine, runtime/startup та apt simulation; logs `/tmp/git-manager-b091-{tests,verify}.log`. Останній опублікований GitHub Actions run `42060390691` успішний; поточні зміни перевірені локально. Особисте схвалення очікується.

## B090 — Не працює Integrate Main

- Репорт користувача 2026-11-05: Integrate Main не працює; це базовий і пріоритетний сценарій. Попередні зелені тести не доводять працездатності конкретного користувацького шляху.
- Негайно запустити виконавця: відтворення від кнопки до actual Git state на тимчасових репозиторіях, виправлення й цільова регресія. Збірка, перевірка та доставка пакета централізовані після freeze.
- Уточнення: користувач натискав пункт у dropdown. Причина підтверджена failing baseline: `aboutToShow` запускав async context read, а `applyFlowContext()` видаляв натиснутий QAction через `clear()` до mouseRelease. Відкритий список тепер зберігається; перебудова виконується після закриття меню й завершення QAction::triggered.
- Окреме уточнення про Start Feature зняте користувачем: основна кнопка фактично показує Finish Feature. Read-only перевірка підтвердила configured parent і відсутність нових локальних parent commits; робочий репозиторій не використовувався для пробних інтеграцій. Для появи Integrate важливий configured parent фічі, а не довільна production branch.
- Доставлено `build/packages/git-manager_0.9.12_amd64.deb`, SHA-256 `d043659ec4b7312d90c847b47b30ae1566a6aaed8b9f30e42c2bd3bdff526cfc`. Package verifier перевірив launcher, engine, runtime/startup та apt simulation. FlowToolbar **17 pass**, ToolbarMenus **7 pass**, без failures/skips: actual dropdown press → async refresh → release → Run → parent/feature blobs, Full/Light × Main/History; автоматичний base→feature context без ручного refresh. Logs `/tmp/git-manager-b090-{regression-before.txt,final-tests.log,package-verify.log}`. Особисте схвалення користувача очікується.

## B089 — Недоступний remote досі не позначається

- Повторний репорт користувача: автоматичні перевірки не позначають відсутній remote репозиторій у sidebar. Перевірити реальний error/diagnostics → classification → normalized path → sidebar, зберегти тиху фонову поведінку B087.
- Виконавця запущено одразу; збірка й перевірки централізовані.
- 0.9.11: у availability передаються також server diagnostics; класифікатор розпізнає Git daemon/SSH/GitLab відмови. RepositoryGroups пройшов, включно з двома actual automatic Fetch через локальний TCP Git protocol та перевіркою перекреслення/tooltip без popup. Набір додано в GitHub Actions. Загальний timeout/auth failure не оголошується відсутнім remote.

## B086–B088 — Amend, тихий фоновий Fetch та кнопки помилки

- B086: окрема кнопка Amend Commit не виконує коміт. Відтворити actual click/submit, перевірити commit/index/Working на тимчасовій fixture.
- B087: не показувати повідомлень про невдалу фонову перевірку доступності host/remote; періодичні невдачі мають бути тихими. Явні операції користувача зберігають повідомлення про помилки.
- B088: Close не закриває діалог повідомлення, Show Details не відкриває деталі. Перевірити справжні кліки й повторні повідомлення.
- Виконавці запускаються одразу; області розділені, збірка й перевірки централізовані після freeze.
- B086: standalone Amend скидав selected paths, на відміну від Commit. Тепер stage/commit лише вибраного scope, без selection — поточний Index. Actual toolbar/Submit у Main/History з незміненим message перевіряє amended blob і збереження стороннього staging/Working; clean/partial і dialog Stage/Unstage теж пройшли.
- B087: automatic Fetch не відкриває error dialogs, але зберігає diagnostics/availability. Ручні помилки об'єднуються в один видимий діалог.
- B088: error dialog належить активному modal descendant, визначеному через QObject parents через межі вікон. Actual mouse clicks Details show/hide, оновлення відкритих деталей і Close пройшли, включно з modal operation.
- Доставлено `build/packages/git-manager_0.9.11_amd64.deb`; package verifier перевірив app/engine/launcher/runtime/startup/apt simulation. SHA-256 `29ccb314067bc6c572322db4d63599127dc3b10061ab4b3361c53f5ec850218d`. CommitWorkflow, OperationErrors, LogErrorDialogs, RepositoryGroups: усі чотири CTest suites пройшли. Особисте схвалення очікується.

## B085 — Позначати недоступний remote репозиторій у лівій панелі

- Репорт користувача після startup Fetch: `ERROR: Repository not found`. Якщо фактичний Fetch повідомив, що remote репозиторій відсутній або недоступний, перекреслювати назву відповідного локального репозиторію в лівій панелі й показувати tooltip із причиною та назвою remote. Не стверджувати, що remote видалено: можлива відмова в доступі.
- Стан прив'язати до нормалізованого шляху, врахувати ручний і фоновий Fetch, Open/Recent/group/filter рядки; успішний Fetch прибирає позначку. Загальні мережеві збої не повинні перекреслювати назву. Не змінювати Git config або remote.
- Виконавця запущено одразу; production і цільові тести, без локального build/commit. Центральна збірка після freeze.
- Доставлено 0.9.10: actual Fetch completion передає path/remote/URL/outcome у sidebar; session state перекреслює Open/Recent/group/filter rows і показує причину в tooltip. Успіх скидає лише matching remote; stale URL й timeout не створюють нової позначки. RepositoryGroups **5 pass**, без skips, включно з real Fetch зняттям позначки; screenshot перекреслення переглянуто. Package verifier пройшов: `build/packages/git-manager_0.9.10_amd64.deb`, SHA-256 `0076072d22ec1a21912c917b819cb485c9bda8badd50dcdb296a9d5e098b9ed8`. Особиста перевірка очікується; remote недоступність не доводить його видалення.

## B084 — Документні індикатори staging у списках файлів

- Референс користувача 2026-10-30: `.reference/codex-clipboard-xyUC3I.png`. У верхньому unstaged списку жовтий контур документа; у нижньому staged — документ із позначкою. Замінити лише візуалізацію staging checkbox у Main і Commit, зберегти штатні Stage/Unstage через клік, клавіатуру, accessibility та окремий partial стан.
- Виконавця запущено одразу. Власність: production і цільові UI-тести; збірка й коміт централізовані після freeze.
- Доставлено 0.9.9: контур документа для Unstaged, документ із галочкою для Staged, мінус для Partial. Native check role/hit area збережені; Space канонізує column 0 й перевіряє checkability. Файлові tree/list delegates зберігають текстові стани, Commit hint оновлений. FilePresentation **5 pass**, без skips, після фінальної правки підказки цільовий сценарій повторно пройшов. Перевірені actual index blobs і незмінність Working bytes, Main/History/Commit screenshots переглянуті. Package verifier пройшов: `build/packages/git-manager_0.9.9_amd64.deb`, SHA-256 `bc15943ba1e9c2fe2cbda2be6fbc2b669dbf1bd221ca19726509ec83d0172607`. Особиста перевірка користувачем очікується.

## B083 — Кнопки не показують стан натиснення

- Репорт користувача 2026-10-30: після регресії кнопки не мають видимого відгуку під час натиснення.
- Перевірити глобальну тему, локальні стилі й власне малювання кнопок, повернути чіткий стан `pressed` у світлій і темній темах, зберігши іконки, палітру й компактний toolbar. Не додавати декоративної анімації замість звичайного Qt feedback.
- Виконавця запущено одразу. Власність: стилі/код кнопок і цільова UI-перевірка; збірка централізована після freeze.
- Причина: локальні QSS ToolBar/CommitToolBar задавали геометрію без pressed background; у темі System немає глобального pressed override CustomTheme. Додано локальні palette-based hover/pressed, checked+pressed та menu-button pressed, без зміни іконок чи геометрії. Targeted ToolbarMenus pressed feedback (compact/text, checked) та actual dropdown пройшли; idle/pressed screenshots переглянуті. Доставлено `build/packages/git-manager_0.9.8_amd64.deb`, package verifier пройшов; SHA-256 `2c1d7db1ea3594837e6492cbf39ce4c143e0805f68b0143dbc0a1a6b7ce821b1`. Особиста перевірка очікується.

## B082 — Помилка «Repository not found» під час запуску

- Репорт користувача: на старті Git Manager з'являється діалог `ERROR: Repository not found`.
- Дослідити startup auto-fetch, автентифікацію та обробку remote; порівняти з ручним Fetch. Фактичні помилки мають залишатися діалогами з контекстом репозиторію, remote й операції. Не змінювати робочі репозиторії і не виводити приватні URL або секрети.
- Виконавця запущено одразу. Власність: відповідний код і цільові тести; збірка та коміт централізовані після freeze.
- Підтверджено startup Automatic Fetch; remote/auth path спільний із ручним Fetch. Підготовлено контекстний діалог (операція, repository, remote, raw reason, Configure Remotes, Copy Error). Центральна збірка й три targeted fetch rows пройшли (5 pass з init/cleanup), без skips. Причина серверної відмови не встановлена; очікуємо Copy Error користувача. Новий пакет ще не доставлено, доступ до користувацьких remote/config не змінено.
- Повторно користувач підтвердив: старий діалог і Copy Error не мали додаткових даних. Доставлено діагностичну 0.9.7 (`build/packages/git-manager_0.9.7_amd64.deb`), package verifier пройшов. SHA-256 `e93c8019c9a46778d7e632b90db1b7fe53547fb2ea3efb9c1d49af74bdd3cee0`. OperationErrors **19 pass**, без skips. CI 0.9.6 відмовив лише на застарілому очікуванні слова merge; перевірку оновлено під явний Force With Lease. Причину відмови реального remote ще не встановлено.

## B081 — Дії з гілкою з дерева та клавіша Delete

- Референс `.reference/Screenshot_20261030_085104.png`: ПКМ локальної гілки містить Checkout, Merge, Rebase, Fast-Forward Merge, Push, Push To, Log, Reset, Reset Advanced, Rename, Delete, Set Tracked Branch, Stop Tracking і Copy.
- Клавіша Delete на вибраній гілці має відкривати чинний діалог видалення. Пункти меню повинні викликати реальні підтримувані дії з конкретної вибраної гілки, без заглушок; небезпечні сценарії лишаються під чинним review/confirmation. Зберегти команди для remote branches, tags і stash.
- Виконавця запущено одразу; зміни обмежені ReferenceView та цільовим тестом, збірка централізована після freeze.
- Доставлено у 0.9.6. Меню підключене до чинних handlers; Delete працює на вибраній неактивній локальній гілці. Прибрано legacy перенаправлення selection на HEAD у persistent tree; робочий контекст збережений на HEAD. BranchTracking: **29 pass**, без skips; screenshot меню переглянутий.

## B077–B080 — Стабільність панелей, rebase Push, видалені remote-гілки, New Feature

- B077: під час комітів вікно й панелі самовільно змінюють розміри; зберігати геометрію користувача при refresh/commit.
- B078: non-fast-forward після rebase не означає нові remote-правки. Приклад користувача: `7cb04c5b` і `ac8f07cf` мають ідентичні правки за range-diff. Потрібні Fetch, review і явний Force Push із lease; без автоматичного force та без безумовної поради merge.
- B079: відсутні remote-гілки не блокують Fetch; review дозволяє явно видалити навіть unmerged local branch; видалені remote refs мають зникати з дерева.
- B080: New Feature — звичайне текстове Name на всю ширину, вдвічі вужчий діалог, без Advanced Options.
- Чотирьох medium-виконавців запущено одразу; збірка й цільові перевірки централізовано після freeze. Особиста перевірка ще очікується.
- Доставлено `build/packages/git-manager_0.9.6_amd64.deb`, SHA-256 `1cbf3245b127fba92de48c6c27e4b956ccbefba9ee5c39907bf13fcdb58d46e2`. Package verifier пройшов із фактичним запуском binary та engine. Output відкривається лише явно; Main/History geometry перевірені після commit/error/refresh. PushWorkflow, BranchNaming, GitFlowRemoteStart, WorkspacePanels пройшли; CommitWorkflow: 18 сценаріїв пройшли спочатку, застаріле очікування auto-Output оновлене й цей сценарій окремо повторно пройшов. Start Support теж пройшов. Нові референси 30 жовтня враховані; screenshots New Feature/menu/tracking переглянуті. Особисте схвалення користувача ще очікується.

## B074–B076 — Усі помилки діалогами, upstream і звичайний Fetch

- Прямі репорти користувача після 0.9.4: Pull preflight лишав причину лише в Output; local feature/smart-actions не мав upstream попри origin branch; технічний Prune and Review на ordinary Fetch незрозумілий. Виконавців запущено одразу; документацію оновлено після доставки.
- B074: common sink для actual `LogEntry::Error`, збережені reason/details/context, Copy Error/Show Output, queued worker snapshots, aggregation та no duplicate specialized dialogs. Inline-only actual failures Clone/Init, Flow/rebase/subtree/bisect/reset/rename, редакторів/conflict solver/LLM також підключені. Фонові actual failures показуються; Cancel не Error. LogErrorDialogs **12 pass**, OperationErrors **18**; BranchNaming та IndexEditorDeletion пройшли.
- B075: root відновив actual workspace upstream на origin/feature/smart-actions (попередній CLI Push root був без `-u`). App Push уже налаштовував upstream після успіху; додано guarded Track and Pull для cached same-name origin branch з перевіркою refs/config locks та snapshot. BranchTracking **24 pass**; PushWorkflow і CommitWorkflow пройшли після дозволу localhost у sandbox.
- B076: один review відсутніх remote branches з Keep Local Branches / Delete Selected, без Prune and Review. Локальний marker `deleted on remote` після confirmed Fetch, unchanged keep-list не питає знову; atomic deletion reviewed local+stale cached ref з guards, permanent fetch pruning preference не змінюється.
- Доставлено `build/packages/git-manager_0.9.5_amd64.deb`, actual launcher/runtime/engine/icon/apt upgrade verification пройшли. SHA-256 `a17f0afa97aa7cb314287d1d2495246260216b773b1442edcef4d758c8d46792`. Нова особиста перевірка користувачем ще очікується.

## B073 — Нова іконка не з'явилася в панелі задач

- Репорт після встановлення 0.9.3. Installed PNG та desktop/app ID перевірені: asset правильний, duplicate SVG/локального desktop override немає. KDE lookup знайшов встановлений PNG. Оновлення kbuildsycoca6 не змінило спостереження користувача; саму причину bitmap cache не доведено.
- У 0.9.4 desktop/packaging використовують artwork key `io.github.justbettercode.GitManager.app`, Application — named theme icon із вбудованим PNG fallback. App ID/desktop filename/StartupWMClass збережені. Видалено власні window-icon overrides GitFlowDialog; кнопки Flow зберігають command glyphs.
- Пакет передано до документації: `build/packages/git-manager_0.9.4_amd64.deb`. Package verifier пройшов, KDE lookup із розпакованого пакета повернув новий `.app.png`; actual panel після встановлення перевіряє користувач. SHA-256 `b08dfecdcf567740804221dece4fcf344a9db5d5012bd411cea5827daf8478f3`.

## B072 — Нова іконка застосунку

- Користувач надав PNG «Yellow branch on app icon» та призначив його новою іконкою застосунку. Medium-виконавця запущено одразу для підключення оригінального PNG у Qt window/app icon та Linux launcher/package; command/toolbar icons не змінювати.
- Це скасовує попередній Lucide git-fork лише для app icon. Не переносити Downloads path у код; зберегти наданий PNG як repository asset, desktop використовує масштабування іконки. Передана 0.9.2 не перебудовується; входить до 0.9.3.
- Результат: оригінальний PNG у `rsrc/git-manager.png`, Qt app/window/About та desktop launcher; встановлюється в стандартний hicolor slot. Package verifier звірив bytes з оригінальним asset і desktop Icon. Доставлено у 0.9.3, command icons збережені.

## B071 — Options: без горизонтального скролу, вертикальний за потреби

- Репорт користувача 2026-10-25: на сторінках Options одночасно видно горизонтальний і вертикальний scrollbars. Горизонтального не має бути ніколи; вертикальний — лише коли вміст не вміщується по висоті.
- Medium-виконавця запущено одразу. Перевірити outer scroll areas та вкладені елементи всіх сторінок; прибрати horizontal scrolling без обрізання доступних налаштувань, дозволити layout/labels адаптуватися до ширини. Не міняти scrollbar policy всього застосунку.
- Результат: кожна сторінка має власний scroll area, horizontal AlwaysOff, vertical AsNeeded; довгі labels переносяться, hidden pages не визначають overflow поточної. SettingsDialog suite пройшов, включно з all-pages geometry та short/tall cases; screenshot переглянутий. Доставлено у 0.9.3.

## B070 — Повернути кольорове розрізнення неопублікованих локальних комітів

- Репорт користувача після 0.9.2: зникла кольорова диференціація локальних комітів. За прямою вказівкою виконавця запущено одразу, паралельно з B069; наступний пакет — 0.9.3 без окремої package revision.
- Причина підтверджена в `CommitList::publicationSnapshot`: реалізація B050/B064 звузила orange до active HEAD/configured upstream. За відсутнього upstream GIT_ENOTFOUND одразу давав valid, але порожні набори; інші local branches не враховувалися. Таке звуження втратило попередню ознаку global unpublished.
- Виправлення: orange — об'єднання global local-heads-minus-cached-remotes і active outgoing; green — active upstream-minus-local, із пріоритетом incoming при локальному upstream. Ref labels лишаються на actual tips. Cache враховує всі relevant refs/HEAD/upstream/shallow, невдалий розрахунок не кешується як успішний. Paint не обходить історію.
- Результат: CommitPublication suite пройшов; no-upstream/other-local branch, remote-ref та config-only invalidation перевірені, новий screenshot показує orange поза active pair. Невдалий snapshot повторюється при refresh; GraphReaderLifetime збережений. Доставлено у 0.9.3.

## B069 — Великий файл: зберігати панель порівняння та Force Compare

- Вимога користувача 2026-10-25, референс `.reference/Screenshot_20261025_141953.png`: якщо файл завеликий для автоматичного diff, **не прибирати й не ламати порівняння**. Зберегти панель змін, поточні сторони/режим і контекст HEAD/Index/Working; у області вмісту показати зрозуміле пояснення й інформацію про файл та явну кнопку **Force Compare**.
- Текстовий опис референсу: `Changes of … — HEAD vs. Index`, дві області side-by-side, зверху Force Compare та перемикачі Unified/Side by Side/Compact/Ignore WS. Справа замість diff наведено причину binary detection (invalid character із позицією), File length і SHA hash. Зображення доводить цей вигляд для binary-файла; вимога застосувати такий підхід до великих файлів — пряма вказівка користувача, а не висновок про розмір файла зі screenshot.
- Перевірка коду: `DoubleTreeWidget::loadEditorContent` при untracked >1 MiB автоматично переводить Side by Side в Unified; binary/image також переводяться в Unified. `FileWidget` має окреме повідомлення LargeDiffNotice та Load Diff для untracked >1 MiB або tracked diff >10 000 changed lines. Отже, чинний fallback/notice не відповідає вимозі зберегти вибране порівняння з Force Compare. Це перевірка коду, не runtime-відтворення нового репорту.
- Force Compare має явно запускати порівняння вибраного файла попри автоматичний size/line limit, зі збереженням вибраних сторін та актуальності snapshot; не знімати backend-захист binary Stage/Unstage. Великі файли не читати й не хешувати синхронно в GUI до явної дії; пояснення має розрізняти size limit і binary detection.
- Результат: requested Side by Side/Unified збережений, placeholder пояснює limit, явні async Force Compare/Cancel; generation/HEAD/index/Working guards відкидають stale result. Примусовий перегляд явно read-only, звичайні canonical block дії збережені. Цільовий Workspace **9 pass**, SideBySideDiff **13 pass**, без skips; Main/History screenshots переглянуті. Виявлений teardown crash усунуто QPointer та cancellation без UI у destructor. Доставлено у 0.9.3; 0.9.2 не перебудовували.

Поточна збірка за уточненням користувача 2026-10-25 має версію **0.9.2**. Попередня підготовча назва 0.9.0-2 відкликана; історичні поставки 0.9.0 не перейменовуються.

Правило наступних випусків за вказівкою користувача: без числових пакетних суфіксів `-1`/`-2`; піднімати останню цифру версії застосунку й використовувати її без окремої revision. Уже переданий 0.9.2-1 не перебудовувати й не перейменовувати; зміну CMake/packaging застосувати під час наступного випуску з новою patch-версією.

Пакет `build/packages/git-manager_0.9.2-1_amd64.deb` передано користувачеві 2026-10-25. Фактичні runtime/launcher/engine/dependencies та apt upgrade simulation 0.9.0 → 0.9.2-1 пройшли (`/tmp/git-manager-0.9.2-package-verify.log`), SHA-256 `263f7276466c5b0c408b854e4a35e2a849e5b5aba292d62cd896c2025dae0d16`. До нього включені реалізовані B046–B064, B066–B068 та Split GC recovery B032; попередні «пакет готується» нижче описують час запису. B065 реалізований, remote CI успішний; доказ першої main publication ще очікується. Subtree Reset відкладено; увесь напрям subtree має найнижчий пріоритет. Особисте схвалення пакета ще очікується.

## B068 — Готові приклади шаблонів commit message

- Вимога користувача 2026-10-25: додати кілька нормальних стандартних commit templates, щоб було зрозуміло, як вони працюють; більше двох допустимо, якщо приклади корисні.
- Додати до чинного вибору шаблонів зрозумілі готові приклади короткого message, Conventional Commits (`feat`/`fix`), refactor, tests і docs. Показати, що користувач замінює у subject/body, без автоматичного Commit чи заміни власних шаблонів.
- Результат 2026-10-25: Commit → Templates → Examples має 9 готових прикладів: Blank, Short, feat/fix/refactor/test/docs/chore та Summary and changed files. `[текст]` замінюється користувачем, `%|` задає cursor, `${files:3}` вставляє staged filenames. Configure → Use an example заповнює редагований candidate, Add/OK зберігає як власний шаблон. Власні templates/default і preferences не перезаписуються прикладами. commitMessageTemplate **9 pass**, без skips (`/tmp/git-manager-template-final-tests.log`); новий пакет готується.

## B067 — Working Files і журнал прив'язані до активної гілки

- Вимога користувача 2026-10-25: **Working Files і журнал завжди на активній (checkout) гілці**. Сам вибір іншої гілки в дереві не має переключати їхню базову гілку; фактичний Checkout змінює активну гілку й оновлює обидві панелі.
- Перевірка коду: `RepoView` передає `ReferenceWidget::referenceChanged` безпосередньо в `mCommits->setReference(ref)`, а `referenceSelected` вибирає commit цільового ref. Отже, навігаційний вибір наразі змінює журнал незалежно від HEAD; потрібне розділення selection для команд над ref і робочого контексту HEAD. Не заблокувати явний перегляд історичного коміту, stash або спеціальний subtree перегляд; їхню поведінку звірити з цією вимогою окремо.
- Результат 2026-10-25: журнал початково прив'язаний до actual HEAD; branch selection не змінює Working Files чи journal root, Checkout оновлює їх лише після успіху. Явний historical selection збережений. OperationErrors **14 pass**, ClipboardActions **6 pass**, Workspace historical metadata й partial Commit перевірені після інтеграції. Новий пакет готується.

Користувач схвалив реалізацію поточного етапу 2026-10-24 і визначив фінальну версію **0.9.0**. Етап закрито після успішного GitHub Actions; незавершені записи нижче залишаються для наступних цілей. Історичні згадки 0.3 та Alpha збережені як історія, а не чинний номер релізу.

## B065 — Release flow та автоматичні теги

- Пряме побажання користувача після завершення 0.9.0: додати GitHub release flow та автотеги.
- Після успішних перевірок релізного коміту в `main` створювати тег `vX.Y.Z` за версією проєкту та GitHub Release з `.deb`, SHA-256 і файлом версії. Пакет має відповідати саме позначеному коміту.
- Повторний запуск не створює дублікатів, не переносить наявний тег і не запускає нескінченний цикл збірок. Конфлікт версії/тега чи помилка публікації мають бути видимими. PR-запуски не публікують релізи.
- Статус 2026-10-25: workflow/helper реалізовані; **10 локальних contract tests**, actionlint та syntax check пройшли. Публікація використовує незмінний artifact успішної збірки main, перевіряє tag SHA й assets, підтримує retry без перезапису. Remote CI [40191241756](https://github.com/just-better-code/git-manager/actions/runs/40191241756) успішний: 25 suites без failures/skips, Workspace, release contracts і verified package; завантажені artifact/checksum звірені. Release job для feature коректно skipped. Перша main publication ще не підтверджена; B065 не закритий. Деталі — `docs/RELEASING.md`.

## B066 — Діалоги помилок локальних Git-операцій

- Репорт після 0.9.0: blocked Checkout main через docs/BACKLOG.md показав причину лише в Output. Попереднє побажання користувача — показувати помилки діалогом — охоплено для Fetch/Push, але пропущено у спільному локальному error handler.
- Показувати діалог із причиною, конфліктними файлами, деталями й переходом до Output. Зберегти журнал, незакомічені bytes та штатну відмову checkout. Fetch/Push залишають власні діалоги, фоновий Fetch не створює popup.
- Статус: реалізовано; OperationErrors **7 pass**, 0 failed/skipped (`/tmp/git-manager-backlog-operation-errors.txt`). Blocked checkout показує reason/files/details і Show Output, Working/index/untracked лишаються незмінними; queued dialog скасовується із закриттям owner, Fetch зберігає окремі interactive/background правила. Пакет зі зміною ще готується. B063 потребує додатково кнопок Commit/Stash у сценарії відмови.

Поточна ціль 2026-10-25 — закрити беклог реалізацією й перевірками. B065/B066 перенумеровані з дубльованих B046/B047; B046/B047 нижче зберігають номери репортів цього чату. Завершення потребує перевіреного встановлюваного пакета й особистої перевірки користувачем.

Завершений етап: усі stash у дереві й погоджені B001–B007; доставлено Alpha 1 revision 2. Користувач окремо дозволив паралельну роботу субагентів. Збірки, перевірки та пакування координуються централізовано, без одночасного запису кількох збірок у `build/release`. Загальна ціль лишається активною; завершення цих пунктів не є схваленням усього продукту.

Етап після `83f81023` завершений у Alpha 1 revision 3: частковий Stage/Unstage блоків безпосередньо в side-by-side та B008 Undo Last Commit. Збереження решти staging, working bytes і staging інших файлів підтверджене цільовими temp-repo перевірками. Display patch не використовується для запису index.

Під час етапу користувач явно пріоритезував B008 — Undo Last Commit. Його реалізовано третім субагентом паралельно зі Stage/Unstage. Пакет `build/packages/git-manager_0.2.0~alpha.1-3_amd64.deb` пройшов runtime/launcher/engine та simulated apt upgrade revision 2→3. На цьому етапі нові B009–B011 були додані в чергу; їх завершення описане нижче. Весь продукт ще не схвалений користувачем.

Пакет `build/packages/git-manager_0.2.0~alpha.1-2_amd64.deb` пройшов runtime/launcher/engine та simulated apt upgrade revision 1→2. Усі B001–B007 увійшли до цього пакета.

Етап B009–B012 після `38c6571d` завершений окремими комітами: Flow `3f9d8a4b`, граф Merge/Rebase `f1a05451`, remote workflow `b86a9bfc`, block actions `1f30a403`. Загальний пакет revision 4 пройшов runtime/launcher/engine і simulated apt upgrade 3→4; наданий користувачеві для перевірки. Усі записи перевіряються лише на тимчасових repositories/local bare remotes. Загальна ціль ще не схвалена.

Етап після `cf33e42c` завершений: групи/пошук репозиторіїв `673a5bdc`, Flow finish options/recovery `a64b9782`, вибірковий stash і rename за OID `f95311ad`, three-way Index Editor navigation/overview `47d0af65`. RepositoryGroups 4 pass, IndexEditorNavigation 5 pass + фінальний screenshot slot 3 pass, FlowFinishOptions 9 pass (решта) + 3 pass (виправлений UI fixture), legacy GitFlow 14 pass, SelectiveStash 13 pass, цільовий Workspace 7 pass. Код і screenshots перевірені; B013–B014 також завершені й включені до перевіреної revision 5. Фінальна версія повного гола — 0.3 за уточненням користувача. Типові Flow-параметри підтверджуються локальною документацією pinned engine; окремого референсу finish options немає.

## B013 — Простий вибір зовнішнього Diff/Merge

- Репорт: `.reference/Screenshot_20261022_212329.png`, revision 4. Detected Tools показує не встановлені/недоступні програми, які не можна вибрати. Нижня частина з Use for Diff / Advanced / User Defined Tools лишається надто складною.
- Вимога: показувати доступні програми; зліва radio для поточного інструмента, arguments редагуються безпосередньо в кожному рядку. Власна команда вмикається явним checkbox `Use custom` / `Allow custom`. Не зберігати поточну складну нижню конфігурацію. Потреба стосується окремих Diff і Merge (раніше було два поля).
- Статус: реалізовано й перевірено, `8de56c34`. Окремі Diff/Merge, тільки found presets, radio і inline args, Use custom та збережені definitions без Advanced/Add/Remove; відкриття діалогу не змінює конфіг, native *.tool/*.cmd та shell flags збережені, колізії назв не стирають custom. Settings оновлює обидва selections. ExternalToolsDialog 6 pass, після зменшення порожнього простору screenshot slot 3 pass; `/tmp/git-manager-revision5-{external_tools_dialog-final,external-compact}.log`, screenshot переглянутий. Включено до перевіреного пакета revision 5.

## B014 — Заміна пробілів у назвах гілок

- Пряме побажання користувача: опція в конфігурації для заміни пробілів заданим символом при іменуванні гілки, як у SmartGit.
- Реалізувати явне вмикання й налаштовуваний replacement (типовий приклад `-`); охопити звичайне створення/перейменування гілок і Git Flow. Залишити кінцеву перевірку коректності Git ref, не змінювати вже наявні гілки або префікси приховано.
- Статус: реалізовано й перевірено, `cc5167b0`. General checkbox + replacement, default off/`-`; helper змінює видимий input зі збереженням cursor, New/Rename та Flow Start, кінцева Git ref validation. Existing refs/Flow prefixes не змінюються. BranchNaming 6 pass із реальними create/rename/Flow Start на temp repos; `/tmp/git-manager-revision5-BranchNaming-final.log`. Скриншоти General та назви переглянуті. Включено до перевіреного пакета revision 5.

## B001 — Некоректне жовте накладання в side-by-side diff

- Статус: виправлено, перевірено, включено до revision 2.
- Репорт: «накладений жовтий діф некоректний. як він може бути там взагалі».
- Референс: `.reference/Screenshot_20261022_192944.png`, Alpha 1 revision 1, порівняння `DiffEditor.cpp`.
- Потрібно перевірити межі жовтого зміненого блока й центрального з’єднання при згорнутому контексті та прокрутці. Причина ще не встановлена.
- Попередня діагностика: простий випадок двох змін поза viewport не відтворив проблему. Тимчасовий патч тесту — `/tmp/git-manager-overlay-investigation.patch`, журнал — `/tmp/git-manager-overlay-tests.log`; ці файли не є частиною Git і не доводять виправлення.
- Відтворений дефект: нерівна заміна має amber лише для парних рядків, green/red для надлишкових вставок/видалень, але центральне з’єднання та рамка були amber для всього блока. Самодостатній regression тест відтворив обидва напрямки; `/tmp/git-manager-overlay-diagnostic-run.log`. Зміна кольорових spans не має змінювати логічні блоки навігації/відкату.
- Результат: окрім кольорів, підтверджено обмеження native offscreen geometry. Кінець span тепер обчислюється окремим `rowY(first + count)`, а не додаванням висоти до обмеженої координати початку. `/tmp/git-manager-stage-final-diff-tests.log`: 30 pass з тимчасовою діагностикою; точний screenshot `build/verification/stage-final/overlay-source-177.png` переглянуто, хвіст зник. Тимчасовий тест прибрано, лишено самодостатні insertion/deletion regressions.

## B002 — Незрозуміле попередження про credential store

- Статус: реалізовано, перевірено, включено до revision 2.
- Референс: `.reference/Screenshot_20261022_193305.png`.
- Зараз діалог `No credential store set` пропонує лише OK і не пояснює користь налаштування.
- Вимога користувача: якщо попередження потрібне, пояснити його й вести прямо до місця налаштування; якщо зайве — прибрати.
- Готовність: перевірити тригер (зокрема SSH проти HTTPS), залишити діалог лише за потреби й перевірити перехід до потрібної сторінки або відсутність зайвого діалогу.
- Результат: безумовний modal під час відкриття Settings прибрано; optional helper пояснено поруч із налаштуванням, SSH keys/agent працюють без нього. Відкриття/refresh не змінює Git config. `SettingsDialog`: 6 pass, `/tmp/git-manager-credential-tests.log`.

## B003 — Активація знайдених External Diff / Merge

- Статус: реалізовано, перевірено, включено до revision 2.
- Користувач залишає External Diff/Merge як можливість, але просить спростити їх конфігурацію.
- Зараз є список Detected, проте користувачу доводиться вручну вводити команди.
- Вимога: вибрати знайдений інструмент і активувати для diff або merge; автоматично підставити готову команду й аргументи. Ручне редагування залишити для власних команд.
- Готовність: налаштування справді зберігаються, відновлюються після повторного відкриття та використовуються механізмом запуску; інструмент не вважається підтриманим лише через показ назви.
- Діагностика: рядки Detected не мають `ItemIsSelectable`; після закриття діалогу Settings може перезаписати новий вибір попереднім. Перевірити обидва переходи стану, не лише вигляд кнопок.
- Результат: Use for Diff/Merge активує preset через `diff.tool`/`merge.tool`; custom commands збережені в Advanced, Tools settings перечитує фактичний вибір після закриття діалогу. `external_tools_dialog`: 5 pass; перевірено аргументи dummy executable, reopen та custom override, `/tmp/git-manager-external-tools-tests.log`.

## B004 — Пріоритетне меню Local, прибрати Tools

- Статус: пріоритетний етап реалізований, перевірений, включений до revision 2.
- Користувач просить реалізувати меню Local із референсу; Tools з одним пунктом не потрібне.
- Перевірити єдину команду Tools: перенести до відповідного меню або прибрати дубль, якщо вона вже є деінде; потім прибрати саме меню Tools.
- Готовність: Local містить доречні доступні команди для робочих файлів, а перенесена команда Tools залишається доступною без дублювання; дія й disabled states відповідають поточному репозиторію/вибору.
- Результат: реальні файлові дії зі штатного FileContextMenu, Options у Edit, верхнього Tools немає. Selected-file stage/unstage зберігає staged bytes сусіднього файла, discard скасовується, Ignore/flags доступні; перевірено порядок Remote→Local→Branch. `/tmp/git-manager-stage-final-workspace-tests.log`: 8 pass, `local-menu.png` переглянуто. Rename/reset/fix-line-endings та інші ще не реалізовані частини Local лишаються в parity.

## B005 — Compact Mode у меню toolbar

- Статус: реалізовано, збірка й наявні toolbar persistence перевірки пройшли; включено до revision 2.
- Вимога: у меню ПКМ поруч із Configure Toolbar додати checkable Compact Mode, який прибирає підписи під кнопками.
- Готовність: перемикання діє одразу, зберігається після повторного відкриття; склад, порядок команд і spacers не змінюються, назви лишаються в tooltip.

## B006 — Прибрати кнопку згортання постійної панелі гілок

- Статус: реалізовано, перевірено, включено до revision 2.
- Референс: `.reference/codex-clipboard-fPhajP.png`, стрілка в заголовку Branch праворуч.
- Користувач не бачить користі кнопки; вона ховає вміст і ламає відображення. Прибрати її з постійної панелі.
- Готовність: дерево завжди відкрите в persistent навігації; натискання заголовка також не повинно приховано згортати його. Popup/dropdown-вибір refs у діалогах залишається працездатним.
- Результат: persistent expander прихований і вимкнений; клік заголовка не згортає дерево, popup лишається плоским і працездатним. Перевірено в наявному `branchFoldersFilterAndCheckoutRealReferences`, журнал Workspace вище.

## B007 — Коротка команда gm одним рядком у General

- Статус: реалізовано, перевірено й включено до revision 2.
- Старе `ga` — успадкований launcher alias GitAhead. Нове стандартне ім’я — `gm`; штатна команда пакета `git-manager` зберігається.
- Окрема вкладка Terminal/Command Line зайва. Перенести ім’я/шлях команди й Apply в один рядок General; коротке пояснення — в tooltip.
- Введення тексту не застосовує конфігурацію. Apply має зберегти її й створити shortcut із перевіркою фактичного результату; сторонній файл не перезаписувати. Уже збережені власні name/path не мігрувати примусово.
- Сторінку Plugins користувач вирішив залишити в конфігурації як є; її не ховати й не переносити.
- Результат: один рядок General; default `gm` підтверджений безпосередньо в пакеті. `SettingsDialog`: 7 pass, включно з реальним temp shortcut Apply, незмінністю draft/settings до Apply і захистом стороннього файла; `/tmp/git-manager-delivery-settings.log`.

## B008 — Undo Last Commit у Local

- Статус: реалізовано, перевірено, включено до revision 3.
- Семантика користувача: скасувати останній локальний коміт, додати його зміни до поточних незакомічених змін.
- Робочі файли й untracked bytes залишаються незмінними; HEAD переходить до попереднього коміту, index відповідає новому HEAD, staging очищується. Правки, наявні лише в index і вже відсутні у Working, зберігаються в окремому standalone index backup; не обіцяти, що вони буквально стануть unstaged без зміни Working. Це має бути явно описано в підтвердженні.
- Зберегти захист від stale HEAD/branch/index, блокувань і незавершених Git-операцій. Remote не змінювати. Поведінка першого/merge-коміту, detached HEAD і відомого опублікованого коміту має бути явною.
- Готовність: реальні temp-repo перевірки HEAD/index та byte-exact working/untracked content, наявні staged/dirty changes, stale/lock/cancel/error; доступна команда Local з актуальними enabled states й оновленням панелей.
- Результат: UndoLastCommit 17 pass, включно зі standalone recovery для staging, split index, initial/merge/linked worktree, Cancel/Accept та shallow boundary. `/tmp/git-manager-revision3-undo-final.log`; деталі в DEVELOPMENT.

## B009 — Контекстний Git Flow у toolbar

- Нові референси: `.reference/Screenshot_20261022_200729.png`, `Screenshot_20261022_201158.png`.
- Видима вимога з анотації: основна дія кнопки залежить від поточної гілки й Flow-контексту; без активної feature пропонується Start, для feature — Finish. У меню показані Start Feature / Integrate Develop / Finish Feature / Configure. Точну матрицю Integrate/Finish для основних гілок не вважати доведеною лише цим скріном.
- Не підміняти перевірену Full/Light engine-логіку припущенням зі скріна: окремо визначити доступність дій для кожного preset, release/hotfix/support і pending recovery.
- Статус: реалізовано й перевірено, окремий коміт `3f9d8a4b`. FlowToolbar — 9 pass; після UI-уточнень routing повторно 3 pass. Full/Light, custom prefix, parent-ahead update, finish, інші topics та recovery пройшли. Включено до перевіреного пакета revision 4.

## B010 — Dropdown Apply / Sync / Fetch

- Нові референси: `.reference/Screenshot_20261022_200813.png`, `Screenshot_20261022_200835.png`, `Screenshot_20261022_200849.png`.
- Apply показує список stash; Sync дає вибрати Push then Pull або Pull then Push; dropdown Pull містить Fetch / Fetch All / Fetch More.
- Скріни підтверджують склад і вигляд команд, не точну поведінку Sync/Fetch More. Узгодити її з реальними Git-сценаріями; не запускати наступну мережеву дію після помилки попередньої.
- Статус: реалізовано й перевірено, окремий коміт `b86a9bfc`. Фінальні RemoteActions: 8 pass (4 успішних Sync + 2 submodule сценарії), 7 pass (4 failure guards + pinned-menu/OID), 3 pass (реальний depth/unshallow). Журнали `/tmp/git-manager-revision4-{remote-success,remote-guards,shallow-final}.log`. Перший прогін відтворив startup autofetch race у фікстурах і mutable remote URL guard; виправлено без послаблення assertions. Включено до перевіреного пакета revision 4.

## B011 — Граф і вибір видимих гілок у Merge / Rebase

- Нові референси: `.reference/Screenshot_20261022_201001.png`, `Screenshot_20261022_201116.png`.
- Вибір коміту/гілки через граф із фільтром; окремий Select Branches із групами refs, множинним вибором і Include tracked remote branches.
- Merge показує Create Merge-Commit / Merge to Working Tree / Squash-Merge. Rebase має вибір commit target. Семантику підтвердити окремими тимчасовими Git-фікстурами.
- Статус: реалізовано й перевірено, окремий коміт `f1a05451`. CommitGraphPicker — 5 pass, MergeTarget — 9 pass; реальні target/parents/index/WT, deep selection, ff-кандидати, Cancel/stale та screenshots перевірені. Включено до перевіреного пакета revision 4.

## B012 — Зрозумілі напрямки block actions і звичайний курсор diff

- Репорт: `.reference/Screenshot_20261022_203217.png`, revision 3. Кнопки виглядають усі зліва й спрямованими вліво, хоча очікується відмінність між передачею вправо/вліво та відкатом `×`.
- Перевірити кожний тип блока й порівняння, походження/призначення Stage/Unstage/Discard, доступність і розташування кнопок. Не міняти тільки glyph без правильної семантики дії.
- На всьому центральному полі в користувача resize cursor. Він просить прибрати перетягування цієї межі, зберегти рівні колонки та звичайний arrow cursor на полі / pointer над кнопками.
- Статус: реалізовано й перевірено. SideBySideDiff — 44 pass, включно з 9 комбінаціями Stage/Unstage/Discard × insertion/deletion/replacement та equal-width/cursor/drag. Цільовий Workspace — 9 pass, MergeTarget після інтеграції — 9 pass. Журнали `/tmp/git-manager-revision4-{side-final,workspace-final,merge-integration}.log`; screenshots дій і Main/History переглянуті. Повний CTest не повторювався.
- Узгоджена семантика: Stage — у лівий Index (← або × для видалення), Unstage — у правий Index (→ або × для зняття staged addition), Discard — у правий Working (→ або × для вставки без source). Висота кнопок відповідає target span/boundary; назви/tooltip пояснюють реальну дію. Git operation і logical block IDs не змінювати.

## B015 — Чернетка повідомлення після Undo Last Commit

- Прямий репорт: після Undo Last Commit наступний Commit має пропонувати повідомлення скасованого коміту. Screenshot `.reference/codex-clipboard-yT6EP6.png`.
- Потрібно зберігати повідомлення лише після успішного Undo, відновлювати як редаговану чернетку в наступному Commit dialog; Cancel/error не змінюють draft. Врахувати вже наявний непорожній draft, не затерти його мовчки. Не використовувати message нового HEAD (це вже parent).
- Статус: реалізовано, перевірено: Undo draft UI — 4 pass (`/tmp/git-manager-revision6-undo-draft.log`), порожня й наявна чернетки, Cancel/failure, повне unicode-повідомлення original HEAD, явна заміна й Ctrl+Z. Увійшло до перевіреного пакета revision 6.

## B016 — Перший Push створює remote-гілку; помилка діалогом

- Прямий репорт: `.reference/codex-clipboard-DJ6Bt2.png`. Звичайний Push зупиняється на відсутньому upstream і дає приховані в Output підказки. Якщо remote ще не має поточної локальної гілки, перший Push має створювати її та налаштовувати tracking після успіху.
- Без автоматичного force; відмова сервера/non-fast-forward/credentials/transport errors мають показувати діалог із конкретною причиною й деталями, а не тільки Output. Не повідомляти успіх/не встановлювати tracking після failure. Якщо remote не налаштований, показати зрозумілий діалог із переходом до його конфігурації.
- Статус: реалізовано, PushWorkflow — 14 pass локальних сценаріїв + 3 pass реального server rejection із native result 0 (`/tmp/git-manager-revision6-push-{local,server}.log`). First push, configured remote без cached upstream, no-force rejection, transport/hook details, detached/bare, explicit tag/target, missingremote Configure та async branch/config guards перевірені. Включено в `ffbd54f6`, увійшло до перевіреного пакета revision 6.

## B017 — Tracking-позначка біля локальної гілки

- Побажання користувача: коротка inline-позначка на кшталт `development = origin` у дереві гілок. Screenshot `.reference/codex-clipboard-7pJfKK.png`.
- Показувати upstream/remote та стан синхронізації без відкриття властивостей; зберегти наявні Lucide icons, branch hierarchy і наскрізний фільтр. Точне значення непідписаних символів SmartGit ще не доведене скриншотом; уточнити за первинною документацією перед копіюванням семантики. Локально можна обчислювати точні equal/ahead/behind/diverged/missing states з refs без мережевих запитів.
- Статус: реалізовано, BranchTracking — 4 pass (`/tmp/git-manager-revision6-tracking.log`). Equal/ahead/behind/diverged/missing та counts; async read-only worker, generation/cancel, selection/filter/icons збережені. Увійшло до перевіреного пакета revision 6.

## B018 — Колір локальних неопублікованих комітів у графі

- Побажання користувача: кольором легко відрізняти локальні коміти від remote у графі, як у `.reference/codex-clipboard-YHFSs3.png`.
- Окрема візуальна ознака локально відомих unpublished commits (reachable local, not reachable known remote refs), узгоджена з поточною палітрою та selection, без втрати топології/refs. Не стверджувати live стан сервера без fetch; перевірити точне значення в документації SmartGit перед копіюванням. Обидві перспективи, main graph та graph picker не мають розходитися за семантикою.
- Статус: реалізовано й перевірено: CommitPublication — 3 pass (`/tmp/git-manager-revision6-publication-final.log`), pages/filter/Main/History/picker, known remote reachability та оновлення refs, exact index/config/Working bytes. Переглянуті screenshots; класифікація worker/cached/bounded, без обходу історії у paint. Включено в `ffbd54f6`, увійшло до перевіреного пакета revision 6.

## B019 — Меню Fetch на кнопці Fetch

- Пряма вказівка користувача: перенести dropdown із Pull на Fetch; прибрати пункт Fetch із dropdown, оскільки основна кнопка вже виконує цю дію. Залишити Fetch All і Fetch More….
- Статус: реалізовано. Меню на Fetch, тільки Fetch All / Fetch More…; Pull без меню. Default toolbar отримує Fetch, міграція стосується лише точного старого default; власний набір збережений. RemoteActions dropdown slot — 3 pass, Workspace toolbar migration/persistence — 3 pass (`/tmp/git-manager-revision6-fetch-menu.log`, `toolbar.log`). Увійшло до перевіреного пакета revision 6.

## B020 — Впізнавані образи команд SmartGit у стилі Lucide

- Користувачеві поточні іконки здаються незвичними й не завжди очевидними. Відтворити образи команд із референсів SmartGit у поточному єдиному монохромному стилі Lucide; почати з основного toolbar.
- Переглянути відповідні локальні референси й узгодити glyph із реальною командою. Власні SVG мають використовувати той самий stroke/viewBox/currentColor, світлу/темну палітру та disabled state. Наявну атрибуцію Lucide зберегти.
- Уточнення користувача: не змінювати всі іконки; користувач надасть конкретний список. До цього B020 очікує уточнення, SVG та mappings не змінювати.
- Остаточний список: Stage, Unstage, History Perspective, усі Git Flow (адаптивні стани й розширені дії), Rebase, Merge, Amend Commit. Інші іконки залишити.
- Оновлений пріоритет 2026-10-23: користувач попросив «посунь іконки вверх». B020 береться зараз паралельно з завершенням поточного Step/recovery етапу, перед дальніми функціональними прогалинами. Погоджений список не розширювати; інші SVG/mappings залишити.
- Реалізовано: 15 монохромних MIT SVG у стилі Lucide; Stage — document/check, Unstage — document/minus, graph/history, merge/rebase/amend та всі adaptive/menu/dialog Flow actions. CommandIcons **4 pass**, NativeHistoryRoutes **8**, Workspace Main/History + toolbar persistence **4**, FlowToolbar split routing **3**; нуль skips. Переглянуті Main/History, Flow та light/dark DPR sheets у `build/verification/revision10/`. Pixel assertions враховують лише 1-channel округлення Qt premultiplied antialiasing, як наявний palette test; production renderer не змінювався. Візуальне схвалення користувачем ще очікується.

## B021 — Прибрати Show Tree View

- Пряма вказівка користувача: прибрати команду Show Tree View та пов'язаний старий режим перегляду. Це View/Toggle Tree View і альтернативний single-tree renderer RepoView, не єдине дерево навігації branches/remotes/tags.
- Статус: завершено в `cf7b40a9`: команда/hotkey/toolbar ID, renderer mode та TreeWidget/ColumnView видалені. Старий toolbar ID очищується; основний DoubleTree, history path filter і навігація гілок збережені. Цільовий Workspace — 20 pass решти сценаріїв; окремий Commit dialog після виправлення obsolete provider-row assertion — 3 pass. Push UI після очищення — 5 pass. Main/History screenshots переглянуті. Журнали `/tmp/git-manager-revision6-final-{workspace,commit-dialog,push-ui}.log`.

## B022 — Видалення запису з Index Editor

- Функціональний залишок parity: явне Delete from Index створює чернетку відсутнього entry; лише Save Index записує staged deletion. Порожній staged файл і відсутній запис мають різну семантику.
- Working draft/save незалежні; transfers/manual edit відновлюють entry. Наявність entry має брати участь у native Undo/Redo, включно з порожнім файлом. Cancel/reload/lock/stale не втрачають drafts; стороннє staging й working bytes зберігаються.
- Статус: завершено в `d9928556`. IndexEditorDeletion — 12 pass (`/tmp/git-manager-revision7-index-deletion.log`), exact tracked/added/unborn/split/linked semantics, stale/lock guards, zero-byte vs deletion, native Undo/Redo і незалежні Working drafts. Review presence edge виправлено container undo tokens до перевірок.

## B023 — Відновлення saved staging після Undo

- Функціональний залишок parity: Local → Recover Saved Staging… показує backup поточного worktree, порівнює його з поточним Index і відновлює тільки явно вибрані записи.
- Старий backup містить повний pre-Undo index, а не тільки staged-only paths: UI має пояснювати це. Відновлення не записує Working/HEAD/refs, зберігає інше новіше staging та сам backup; підтримує видалення й standalone backup після split index.
- Статус: завершено в `e5107ecb`. UndoIndexRecovery — 17 pass, після виправлення selected count/ширини кнопки final UI slot — 3 pass (`/tmp/git-manager-revision7-{undo-recovery,recovery-ui-final}.log`). Exact selected/index/Working/refs/backup, новіше стороннє staging/flags, split/linked, deletions, stale/lock/missing/corrupt/missingblob/DF collision/nested-symref guard, Cancel/Restore перевірені. Screenshot переглянутий.

## B024 — Fetch More для гілок та окремий Set Depth

- Звірка з [первинною документацією SmartGit](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Repository/Managing-Remotes) виявила помилку попередньої інтерпретації: Fetch More вибирає додаткові remote branches (плюс optional unshallow), Set Depth окремо керує absolute depth. Старий Fetch More показував лише depth і не працював для повного narrow clone.
- Fetch More має read-only advertisement/Cancel, явний вибір heads, canonical remote-tracking destinations і додавання обраних mappings до майбутніх Fetch лише після успіху. Existing fetch configuration зберігається; remote URL і ordered mappings повторно звіряються під config lock.
- History operations не повинні рухати локальні гілки через custom configured destinations: вони використовують canonical mappings джерел refs/heads. Set Depth дозволяє deepen/shorten або unshallow. Fetch dropdown лишається з двома пунктами, як прямо просив користувач; Set Depth — у Remote і configurable toolbar.
- Статус: завершено в `e5107ecb`. RemoteHistory — 8 pass локальних сценаріїв і 3 actual loopback transport (`/tmp/git-manager-revision7-{remote-history-final,depth-transport-final}.log`). Read-only Cancel, вибір додаткової гілки, future Fetch, insteadOf, stale URL/mappings/configlock, failed network/symbolic destination, 2→5→3→complete, custom local destination invariants і close-active-query перевірені. Native passive updates виправлено transient remote, не лише зміною refspec labels. Screenshots Fetch More/Set Depth переглянуті.

## B025 — Послідовні конфлікти Git Flow finish

- Native git-flow-next 2.1.0 probe відтворив finish release/hotfix: перший conflict topic→production, другий production→development. Другий journal має currentStep=update_children/currentChildBranch; старий UI показував topic→production та обіцяв повний pre-operation rollback.
- Recovery source/target/strategy має походити з поточної фази journal. Abort другого кроку скасовує unfinished child update, зберігаючи вже завершені production merge/tag; UI має чесно це пояснювати. Durable options і локальні no-push/no-fetch guards лишаються чинними.
- Статус: завершено в `9e636380`. GitFlowSequentialRecovery — 6 pass без skips (`/tmp/git-manager-revision7-flow-sequential.log`): 4 release/hotfix × Continue/Abort-second, reopen UI/engine, durable flags, exact refs/content/tag і unchanged remote. Native probe та C++/UI перевірки пройшли; screenshots переглянуті.

## B026 — Native interactive rebase

- Чинний статус: native rebase реалізований; подальші Author/Split/quick actions завершені в B029/R10. Нижче збережений результат початкового етапу, його «відкриті» пункти більше не є окремою чергою.
- Branch / контекст коміту → Rebase Interactively From: повний вибраний діапазон oldest→HEAD, Pick/Reword/Edit/Squash/Fixup/Drop і перестановка. Root підтримується явно; merges flatten лише з підтвердженням, відомі published commits — з окремим підтвердженням. Не обрізати план мовчки.
- Native Git sequencer лишається джерелом стану. Reopen, Continue/Skip/Abort, staging конфліктів і Amend Paused Commit працюють через native Git, без автоматичного Push і без старого libgit2 rebase dispatcher. Користувацьке повідомлення — дані, а не виконуваний shell.
- Захист ignored bytes і shallow ancestry обов'язковий. Окремий Author editor, Split commit та quick shortcuts залишаються наступною роботою.
- Джерело поведінки: [SmartGit Rebase Interactive](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Branch/Rebase-Interactive).
- Результат: реалізовано. InteractiveRebase основний прогін 10 pass; final external native session slot 3 pass після fixture quoting fix. NativeHistoryRoutes 5 pass: Commit focus/native Continue/Abort, очікування завершення worker, збереження draft та явна undoable заміна operation message. Ignored/untracked/flags, shallow parent, missing manifest Abort та no-push invariants перевірені. Screenshots plan/recovery переглянуті; Author/Split залишаються відкритими.

## B027 — Bisect із відновленням сесії

- Branch → Bisect: вибір good/bad через граф, Mark Good/Bad/Skip, first bad або чесний ambiguous result, reopen, Reset до початкової гілки. Підтримати linked worktree й non-ancestor good/bad.
- Owned session використовує native `--no-checkout` + guarded checkout зі збереженням ignored/untracked bytes; після невдалого checkout доступний Retry. Зовнішні checkout-mode сесії теж відкриваються з guarded Reset.
- Джерела: [Git bisect](https://git-scm.com/docs/git-bisect), [SmartGit Bisect](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Bisect).
- Результат: реалізовано, BisectWorkflow 15 pass без skips. Реальні ancestor/non-ancestor, ambiguous skip, dirty/stale/locks/flags, ignored Retry, external session, linked-worktree Reset та UI Start/Cancel/reopen/Mark/Reset перевірені. Screenshot переглянутий; активна сесія позначена в головному вікні.

## B028 — Subtree Add/Pull/Split/Push

- Чинний статус: core operations та навігація/integration з B030 реалізовані. Subtree Reset явно відкладений користувачем; увесь напрям має найнижчий пріоритет. Історичні відкриті пункти нижче не відновлюють цю роботу.
- Remote → Subtree: native Add/Pull у явну relative folder, optional new remote/local subtree branch, full/squash; Split із annotation/rejoin, fast-forward local branch; explicit no-force Push split commit до вибраної remote branch.
- Зберігати working/index поза дозволеною операцією, перевіряти snapshot повторно після confirmation, залишати native merge conflict для звичайного resolution/Abort. Discovery existing native trailers виконується асинхронно.
- Окрема subtree navigation category, root graph markers і точна SmartGit Reset semantics лишаються відкритими; не підміняти їх довільним destructive reset.
- Джерело: [SmartGit Subtrees](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Repository/Subtrees).
- Результат: core operations реалізовані, SubtreeWorkflow 7 pass без skips. Full/squash round trips на локальному bare remote, split index, annotation/rejoin, rejected no-force Push, retained Pull conflict, prefix/native BRE ambiguity, BISECT_START guard, linked worktree й Cancel перевірені. Screenshot Add переглянутий; навігація й Reset залишаються відкритими.

## B029 — Edit Author, Split Commit і швидкі дії історії

- Чинний статус: Author/Split і reviewed Step реалізовані в R9/R10; старе обмеження Step початкового етапу усунено продовженням R10 нижче. Довготривалий Split після GC захищений B032.
- Продовження B026 за [первинним описом SmartGit](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Branch/Rebase-Interactive): author вибраного історичного коміту; Modify із можливістю Step; Split із початковими змінами в Index, послідовними частинами й попередженням про відсутні частини перед фінальним Continue.
- Швидкі Modify/Split/Edit Message/Edit Author/Squash Selected мають заповнювати той самий перевірюваний native plan, без запису Git до Rebase. Старий squash-merge позначити однозначно, не плутати з об'єднанням комітів історії.
- Split має підтримати root без синтетичного зайвого коміту, reopen/Abort, збереження не пов'язаних bytes та явні Continue Anyway / Put Changes Into Index. Перевірки — тільки temp repositories.
- Статус: core-сценарії завершено; межі Step наведені нижче.
- Результат: core реалізовано в `89a9109d`, InteractiveRebase 24 pass без skips; HistoryActions 8, NativeHistoryRoutes 5. Author normal/empty/date, root/ordinary/linked Split, missing parts/Restore, interrupted preparation, Abort, Continue Anyway, native conflicts і Step перевірені. Step зберігає reviewed Reword/Squash/Fixup і явно відмовляє для цих наступних груп; загальна підтримка Step для них лишається відкритою. Виправлено успадкований date cutoff пошуку коміту, fixture лишилась із немонотонними датами. Увійшло до перевіреного пакета revision 9.
- Продовження R10: Step виконує Pick/Reword та Squash/Fixup groups із переглянутими messages, не губить Edit/Split/Author checkpoints; native conflicts/reopen, Amend і реальні post-rewrite mappings перевірені. InteractiveRebase **32 pass**, нуль skips (`/tmp/git-manager-revision10-rebase-final-detailed.log`). Review виявив duplicate break після dirty refusal: pending checkpoint тепер валідовується й використовується повторно; новий regression перевіряє одну паузу та exact final tree. Merge topology/custom exec та advanced autosquash/coalesce лишаються поза реалізацією.

## B030 — Subtree у навігації й графі

- Пріоритет користувача 2026-10-25: **увесь напрям subtree — максимально непріоритетний**. Нових доробок цього напряму зараз не починати; пріоритет мають щоденні Commit/Discard/Checkout/Merge, конфлікти та Git Flow. Наявна реалізація залишається.
- Уточнення користувача 2026-10-25: **Subtree Reset відкласти**. Ця команда виключена з поточної цілі «закрити беклог»; не підміняти її довільним reset. Решта реалізованої subtree-навігації та integration лишається в чинному сценарії.

- Продовження B028: persistent Subtrees category з реальними local refs, folder icons для доведених remote subtree refs, наскрізний фільтр prefix/ref/remote і контекстні Pull/Split/Push із захопленим Record.
- Discovery існуючих native imports — cancellable asynchronous worker/cache; GUI й paint не обходять історію. Root markers — справжні parentless roots, не shallow boundary. Popup refs не змінювати.
- Folder-only subtree вибирає історію prefix; при поверненні до звичайної гілки відновити попередній path filter, зберігши ручні зміни фільтра користувачем. Не створювати фальшиві Git references.
- Статус: навігація реалізована. Точна Reset semantics та автоматичний subtree-aware Merge/Cherry-pick лишаються окремими прогалинами.
- Результат: реалізовано в `89a9109d`, SubtreeNavigation 6 pass без skips: full/squash imports, genuine refs/контекст/фільтр, Main/History root markers, late metadata reset без втрати historical selection, cache/shallow refresh із незмінними refs. Screenshots переглянуті. Raw libgit2 header відрізняє root від shallow graft; Watcher стежить за shallow. Увійшло до перевіреного пакета revision 9.
- Продовження R11 у роботі: generic Merge/Cherry-Pick мають розпізнавати subtree source та застосовувати explicit prefix; full/squash import, commit/no-commit/squash modes, native pending/Commit/Abort/reopen. Невизначена або неоднозначна subtree identity не повинна мовчки переходити до root merge. Точний SmartGit Reset досі не доведений [офіційним описом](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Repository/Subtrees); staging-only restore не підміняє цей пункт.
- Реалізовано й перевірено R11: SubtreeIntegration **13 pass**, SubtreeWorkflow **11**, RemoteActions Sync/Pull **12**, нуль skips. GUI проходить full/squash pending Merge Commit і conflict Cherry-pick Commit/Abort, Cancel та незмінний remote при auto-push preference. Виправлено реальний stale libgit2 index після зовнішнього native resolution: pending Commit виконує checked force reload, перевіряє конфлікти й комітить actual staged blobs. Abort зберігає outside staging або відмовляє до запису; staged rename guard має --no-renames. Reset лишається відкритим.

## B031 — Git Flow remote Track і явний Start fetch

- Під час звірки Full/Light виявлено, що Track показував local topics замість cached remote-only candidates. Джерело має враховувати configured remote й буквальний custom prefix, відкидаючи local/symbolic/інший remote; лишити editable fallback із підказкою Fetch.
- Start має Configured / Fetch / No Fetch, щоб native `gitflow.<topic>.start.fetch=true` не заважав явному локальному offline start. Лише явний вибір додає --fetch/--no-fetch; існуюча конфігурація й finish/recovery contract незмінні.
- Статус: завершено в `626c28f1`. GitFlowRemoteStart 7 pass без skips: Full/Light, custom literal prefix/remote й remote-only decoys, actual Track/upstream, явний Fetch та No Fetch поверх протилежної конфігурації. GitFlowSequentialRecovery 6 pass після інтеграції; finish/recovery contract збережений.

## B032 — Довготривалий Split checkpoint і ручний GC

- Follow-up після поточного етапу: target tree після conflict resolution зберігається checkpoint JSON та звичайними native Git references/reflogs. Окремо перевірити forced reflog expire/prune під час довгої Split pause; Git GC не вважає довільний JSON коренем досяжності.
- За підтвердженої втрати об'єктів додати private tree anchor ref із перевіреним owner nonce й terminal cleanup. Звичайні Split/reopen/Restore/Abort fixtures не є доказом recovery після ручного aggressive GC.
- Результат 2026-10-25: втрата unreachable target tree після forced GC відтворена native probe. Додано private owner-qualified tree anchor до destructive reset; reopen перевіряє session/worktree/source/OID, cleanup видаляє лише власні matching refs. SplitCheckpointGc **10 pass**, InteractiveRebase **32 pass**, без skips: actual GC, Restore/Continue/Abort, main/linked worktrees, missing/changed anchor, retained failed recovery й дві linked sessions. Негативний контроль без anchor справді втрачає tree. Новий пакет готується.

## B033 — Primary Commit під час чистої native pause

- Follow-up інтеграції: перевірити реальну кнопку Commit після останньої Split piece та на Edit pause без staging: вона має відкривати recovery. Branch → Continue Rebase є окремим входом. Початкове source-review припущення про legacy disabled state потребувало runtime-підтвердження.
- Додати точкову UI-перевірку enabled state; не обмежуватися прямим викликом focusPanel, який обходить QAction. Також звірити видимість повідомлення про prepared staging після невдалого Split Abort: prefix може перекриватися native output.
- Статус: перевірено в R10, помилка не підтвердилася. DetailView::isCommitEnabled() перевіряє валідний repository, а не кнопку прихованого composer. NativeHistoryRoutes **8 pass**: реальний toolbar click і QAction з меню відкривають native recovery у двох чистих pause; Continue зберігає tree/private bytes і не робить Push. Abort із HEAD.lock зберігає preparation diagnostic, після зняття lock успішно повторюється. Branch lock первинної fixture не спричиняв помилки, бо та гілка вже мала original OID; замінено правильним HEAD.lock. Production commit-enable/output логіку не змінювали.

## B034 — Автоматизація Bisect

- Продовження B027/parity: реальний Bisect Run з явним review команди, native exit semantics, видимим output, асинхронним виконанням і Stop без неявного Reset. Try Commit — лише після перевірки точного значення в офіційній документації.
- Статус: реалізовано й перевірено в R11. Native Git state залишається джерелом істини; fixtures тільки в тимчасових репозиторіях.
- Результат Bisect: `bb7bf9cc`, **27 pass**, нуль skips (`/tmp/git-manager-revision11-bisect-detailed.log`). Реальні програми/argv, 0/125/126/127/128, failed start/crash/dirty output, process-tree Stop, honest ambiguous search, actual Try OID, external identical session restart, linked worktree та UI Cancel перевірені. Try marker прив'язаний до Unix identity конкретного BISECT_START; native Run/Mark/Reset лишаються джерелом search state. До пакета R11 ще не включено на момент цього запису.

## B035 — Hide View та окреме вікно Output

- Window reference `111319` підтверджує Hide View із поверненням через Focus. Окремий Output зі збереженням того самого журналу й поверненням у workspace — розширення чинного пункту parity-таблиці; screenshot сам по собі не доводить окремого SmartGit Output. Не ламати 4/3 секції Main/History, Maximize/Restore, зміну репозиторію та повторне відкриття.
- Статус: реалізовано й перевірено R11. WorkspacePanels **7 pass** + фінальна root coverage **4**, чинний Workspace focus/maximize/navigation/output **19**; нуль skips. Hide Files звільняє порожні containers, History metadata повертаються; inactive Attach очищає hidden flag правильного owner. Output використовує той самий LogModel, forwarding cancel/copy/live updates і збереження mode/geometry. Первинні focus failures — offscreen parent activation у fixture, production focus logic не змінена. Screenshot QA виявила pending root splitter relayout: перед grab тепер чекаємо hidden-child size 0 та суцільного visible coverage; оновлені Main/History зображення переглянуті, порожньої області немає.

## Прямі правки користувача — пріоритет після зауваження про Git Flow

Другорядні розширення припинено; спершу наступні щоденні сценарії та UI. Зелений тест внутрішніх properties не замінює видимого підпису й натискання справжньої кнопки.

Набір **B036–B044** реалізований у `67dcbe1c` та включений до перевіреної **revision 11**. Пакет пройшов реальний запуск і apt simulation 10→11; переданий для особистої перевірки. Схвалення користувачем і повна ціль 0.3 ще відкриті.

### B045 — Create merge commit має створювати merge-коміт

- Початкове припущення про ігнорування Advanced message не підтвердилось: поля синхронізовані. Temp-repo UI перевірка відтворила справжню причину: Create merge commit із Configured FF робить fast-forward і лишає старе повідомлення feature-коміту. Обидва Merge rows відмовили, обидва Squash rows пройшли (`/tmp/git-manager-finish-audit.log`).
- Виправлення: Strategy default для видимої Merge-стратегії передає no-ff, explicit Advanced FF choices зберігаються. Backend Configured semantics без UI не змінені. Перевірити реальні повідомлення й кількість parents для Merge/Squash через видимі radio, потім оновити пакет.
- Результат: FlowFinishOptions **13 pass**, включно з чотирма actual UI Merge/Squash × main/Advanced messages і exact parent count; Full/Light primary roundtrip **4 pass**, без skips. Логи `/tmp/git-manager-r12-{finish,primary}.log`. Виправлено в `ec554c9a`; перевірений запуском пакет **revision 12** передано користувачеві.

### B036 — Простий контекстний Git Flow

- У feature видима primary дія Finish Feature або Integrate configured parent; на base — Start Feature. Загальний підпис Git Flow не пояснював дію, хоча context визначався.
- Нові оригінали `.reference/Screenshot_20261023_194301.png`, `194351`, `194408`, `194428`, `194448`: компактні Start (name/base), Configure (Light/Full і лише потрібні поля), Integrate (Merge/Rebase/Fetch), Finish (merge/squash/rebase, message, delete local/fetch/delete remote). Advanced згорнутий, без загальної перевантаженої форми операцій.
- Реальні fetch/integrate/finish/remote cleanup, а не візуальні checkbox. Fetch+Integrate приносить нові remote parent commits у feature; конфлікт, Abort і cleanup retry показують фактичний стан. Статус: реалізовано й перевірено R11 — FlowToolbar 11 pass, backend 9, sequential recovery 6; після фінального compact layout/radio — Full/Light roundtrip 4 pass і перегляд восьми форм. Захищені fast-forward/remote lease, no unintended push; особисте схвалення користувача ще очікується.

### B037 — Discard на основній панелі

- `.reference/Screenshot_20261023_194655.png`: окрема конфігурована кнопка Discard біля Stage/Unstage, не лише пункт у віддаленому меню. Підтвердження до втрати вибраних staged/Working changes; інші файли й staging зберігаються.
- Статус: реалізовано й перевірено R11 — DiscardSelection 4 pass, без skips. Actual toolbar Cancel/Accept, literal selected path, незмінність стороннього staging/Working/untracked та HEAD, збереження custom toolbar після reopen.

### B038 — Меню кнопок та окремі команди

- ПКМ кнопки з dropdown відкриває її список дій. Пункти dropdown мають іконки; окремі команди можна розмістити як самостійні toolbar-кнопки без dropdown. ПКМ порожнього toolbar лишає Compact Mode/Configure Toolbar.
- Статус: реалізовано й перевірено R11 — ToolbarMenus 6 pass: actual ПКМ Fetch/Sync/Apply/Flow з іконками, standalone commands без dropdown, persistence та explicit-order Sync на bare remote. Flow menu визначається також через defaultAction; ephemeral stash прив'язаний до OID.

### B039 — About та Support Us

- Виправити старий брендинг About: іконка git-fork, назва Git Manager, фактична версія/build, власний changelog; походження й ліцензії Gittyup/GitAhead зберігаються.
- Support Us прибрати, включно з прихованим Donate в updater. Статус: реалізовано; About і власний changelog переглянуті на screenshot, стару сторінку документації з Donate замінено.

### B040 — Чіткі Merge та Checkout glyphs

- Merge не має виглядати як Create Branch: два входи сходяться в один напрямок зі стрілкою. Checkout має окрему стрілку переходу, включно з меню. Інші іконки не перегенеровувати.
- Статус: реалізовано; CommandIcons 4 pass, palette/DPR sheet і toolbar переглянуті.

### B041 — Видалити Plugins

- Нова пряма вказівка скасовує попереднє рішення залишити Plugins. Видалити сторінки, discovery/framework, script assets/docs/install rules. Корисні whitespace/line-length checks перенести в базовий C++ Diff, без нового plugin framework; Lua тем/лексерів/конфігурації не належить цій вимозі.
- Статус: реалізовано й перевірено R11 — DiffChecks 5 pass. Added-only diagnostics, Unicode/CRLF byte ranges/fix, налаштування й відсутність Plugins UI. Приватні Scintilla headers не потрапляють у Options.

### B042 — Видалити External Diff та External Merge

- Пряма вказівка користувача замінює всі попередні побажання щодо їхнього конфіга: прибрати налаштування, меню й виклики; лишити вбудовані diff та Conflict Solver. Звичайний external editor/file manager/terminal не є зовнішнім diff/merge.
- Статус: реалізовано й перевірено R11: SettingsDialog 9 pass (із геометрією), tools rows прибрані, звичайні editor/file-manager/terminal збережені; builtin Conflict Solver перевірений у Workspace.

### B043 — Файлові фільтри в заголовку Files

- Скріншоти користувача `у-нас.png` і `у-референсі.png`: Subdirectories/Unchanged/Unversioned/Ignored/Assume-Unchanged/Skipped мають бути inline кнопками біля text filter, з власними іконками, checked state та tooltip. Не ховати щоденне керування лише в меню.
- Статус: реалізовано й перевірено R11. Actual header buttons змінюють чинний persisted state, presentation не змінює staging; Main/History та вузька History переглянуті. Використано createFileFilterActions, без дублювання логіки.

### B044 — Стабільна геометрія загальних налаштувань програми

- Уточнення користувача: це **конфіг програми**, Settings/Options. Вікно не повинно стрибати від сторінки чи її вмісту. Git Flow має власні надані скріншоти й окреме компактне компонування. Причина загального конфіга підтверджена: current-page-only sizeHint + currentChanged→adjustSize у SettingsDialog/ConfigDialog; повторний adjustSize на show.
- Статус: реалізовано й перевірено R11. SettingsDialog зберігає вибраний розмір після перемикання сторінок і hide/show; сторінки в scroll area, вікно залишається resizable. Окремий Git Flow не підміняє цю правку.

### B046 — Падіння під час merge master у dev

- Репорт користувача 2026-10-24: під час merge `master` у `dev` встановлений `/usr/bin/git-manager` аварійно завершився із Signal 11 (SEGV). Точний етап merge, наявність конфліктів і стан репозиторію після падіння не встановлені.
- Coredump: 2026-10-24 10:10:27 EEST, PID `185774`, архітектура AMD x86-64; systemd повідомляє про збережений core (28.2M).
- Шлях із репорту: `/var/lib/systemd/coredump/core.git-manager.1000.af21f3f6ae0541fbbb329ae5d63d4ab0.185774.1792825827000000.zst`.
- Наданий stack trace головного потоку: `#0 0x0000591c5c4286c0 n/a (n/a + 0x0)`; `#1 0x0000591c462aea88 n/a (/usr/bin/git-manager + 0x90ca88)`. Символізованого backtrace немає; причина не визначена. У списку модулів — Qt 6.10.2, Wayland і KDE Breeze; причинного зв'язку не встановлено.
- Додатковий apport-репорт користувача зі signature `[heap]+552a6c0`, executable offsets `772229`, `772325`, `5c65a4`, `751049`, `5ed5bc`, `1116b6`, `112af3`, `105774` **точно збігається** з `StacktraceAddressSignature` у `/var/crash/_usr_bin_git-manager.1000.crash` (Date 2026-10-24 10:10:27, package 0.9.0). Це той самий B046, а не нове підтверджене падіння.
- Coredump зіставлено з ELF правильно: apport offsets відраховані від executable mapping, не ELF load base. Signature `+772229` відповідає ELF `+83b229`; точний fingerprint інструкцій і caller frames визначають ланцюг `git_refdb_lookup` → `git_refdb_resolve` → `git_merge_analysis` → `AnnotatedCommit::analysis` → відкладений `RepoView::merge`. Lookup HEAD використовував звільнений приватний repository/refdb handle picker, звідси стрибок у heap. Матеріали `/tmp/git-manager-b046-{gdb,caller,frames,repo}.txt` і core збережені локально.
- Повідомлення apport про obsolete `libsystemd0`/`libudev1` — перевірка версій пакетів, не доведена причина цього SIGSEGV. Не вважати оновлення цих бібліотек виправленням помилки застосунку.
- Результат реалізації 2026-10-25: `CommitGraphPicker::target()` перевідкриває вибраний OID у довготривалому GUI repository; `AnnotatedCommit` утримує сильного власника Repository протягом власного життя. CommitGraphPicker **6 pass**, MergeTarget **9 pass**, без skips: перевірено owner identity, annotation після знищення reader, знищення справжнього dialog/picker до queued merge із allocation churn, фактичні trees/parents та сторонні bytes. Лог `/tmp/git-manager-backlog-integration-tests.log`; пакет із виправленням ще готується.

### B047 — Позначати локальні гілки після видалення їх upstream з origin

- Побажання користувача 2026-10-24: коли гілку видалено з `origin`, відповідна локальна гілка має отримати зрозумілу позначку про відсутність remote/upstream-гілки, а застосунок — запропонувати її локальне видалення.
- Пропозиція має залишати користувачеві вибір; автоматично локальні гілки не видаляти. Перед видаленням враховувати поточну гілку та локальні незлиті коміти, щоб не втратити роботу.
- Результат 2026-10-25: ordinary Fetch перевіряє фактично advertised remote heads; без autoprune пропонує явний Prune and Review, не змінюючи preference. Missing upstream позначений локально, видалення лише вибраних merged/noncurrent/non-worktree гілок після повторної перевірки ref/OID, URL/mappings і locks. BranchTracking **11 pass**, без skips; absent upstream перевіряється в тій самій prepared transaction. Новий пакет готується.

### B048 — Зрозумілий запуск Conflict Solver і double-click конфліктного файла

- Репорт користувача 2026-10-24: незрозуміло, як запустити вбудований Conflict Solver; подвійний клік на конфліктному файлі його не відкриває. Очікування — відкриття розв'язання конфлікту подвійним кліком.
- Пряме уточнення користувача: потрібне **окреме вікно Conflict Solver**, яке відкривається **подвійним кліком на конфліктному файлі**. Перемикання на вбудований Unified diff не задовольняє цю вимогу.
- Read-only перевірка коду: чинне розв'язання конфліктів вбудоване в Unified diff (Use Ours / Use Theirs, Save і staging після resolution); side-by-side для конфлікту перемикається на Unified. Це не окремий діалог resolver. Попереднє формулювання про реалізований Conflict Solver не пояснювало цього обмеження.
- Результат 2026-10-25: double-click конфліктного файла відкриває окремий Conflict Solver у Main/History. Base/Ours/Theirs, editable Result, Save and Mark Resolved, Cancel; stale HEAD/index/Working guards, збереження стороннього staging. ConflictSolver **13 pass**, без skips; обидва screenshots переглянуті. Новий пакет готується.

### B049 — Видимі Abort і Continue під час merge

- Вимога користувача 2026-10-24; новий референс `.reference/Screenshot_20261024_102141.png` переглянуто. Угорі показано повідомлення про merging-state та кнопку Abort.
- Під час конфліктів має бути видима кнопка **Abort** для скасування поточного merge. Коли всі конфлікти розв'язані й стан готовий до продовження, має бути кнопка **Continue** для завершення операції. Доступність має відповідати фактичному Git-стану.
- Continue — пряма вимога користувача; на наданому зображенні ця кнопка не показана.
- Результат 2026-10-25: pending operation має видимі Abort/Continue в обох перспективах; Continue перевіряє actual index без конфліктів і маршрутизується до власника операції. OperationErrors **14 pass**, FlowToolbar **11**, GitFlowSequentialRecovery **6**; Workspace recovery перевірено. Новий пакет готується.

### B050 — Зелене позначення комітів, наявних лише на remote

- Вимога користувача 2026-10-24 до нижнього журналу; референс `.reference/Screenshot_20261024_102141.png` переглянуто.
- Зелені коміти означають коміти, які вже є на remote, але ще відсутні в локальній гілці. Семантику кольору уточнив користувач; позначення має відображати різницю історій remote і локальної гілки.
- Результат 2026-10-25: incoming зелений, outgoing помаранчевий відносно actual HEAD та configured upstream; сторонні refs не змінюють класифікацію. CommitPublication **8 pass**, без skips: equal/outgoing/incoming/diverged, Main/History/picker, pages/filter і unchanged-ref deepen. Shallow boundary bytes інвалідують cache та parsed graph reader. Новий пакет готується.

### B051 — Закривати діалог після успішного завершення операції

- Репорт користувача 2026-10-24: після натискання **Continue Integration** операція успішно виконалася, але замість закриття застосунок показав діалог створення нової feature.
- Очікування: після успішного завершення Continue Integration діалог закривається. Не перемикати його на наступну контекстну дію й не відкривати Start Feature без окремої команди користувача.
- Пряма вимога «і так з усіма»: застосувати таку поведінку до всіх аналогічних діалогів операцій — успішне завершення закриває діалог, а не запускає чи пропонує в ньому іншу операцію. Помилка або незавершений recovery не є успішним завершенням.
- Результат 2026-10-25: успішне завершення Flow, native rebase та subtree operation закриває діалог; pending/conflict/error залишає recovery відкритим. FlowFinishOptions **13 pass**, GitFlowRemoteStart **7**, InteractiveRebase **32**, SubtreeWorkflow **12**, без skips. Новий пакет готується.

### Діагностика репортів B046–B053 — 2026-10-24

Це відкриті завдання на виправлення. Попередні позначки «не розпочато за вказівкою користувача» описують лише історичний стан запису, а не заборону виправлення. Нижче — результати перевірки поточного коду; runtime встановленої збірки окремо не відтворювали, крім аналізу збереженого core. У робочому дереві вже є сторонні незавершені зміни RepoView/OperationErrors; під час цієї діагностики їх не змінювали.

- **B046:** coredump прочитаний через gdb. Головний потік: невідомий target `0x591c5c4286c0`, далі executable frames, потім `QFutureWatcherBase::event` і Qt event loop. Отже, crash відбувся під час доставки завершення асинхронної задачі; dangling callback/object — напрям перевірки, не доведена причина. Installed binary stripped; його build ID `ebdb7b2544f38a430e005bc0448e1009f0995034` відрізняється від поточного `build/release/git-manager` (`00d62f4b5fc8d618ff015b254f0fbbdc166388df`). Не символізувати адреси іншою збіркою. Для точного source frame потрібен matching unstripped binary/debug symbols; core збережений. Системний короткий trace мав лише два frames, gdb розгорнув ланцюг до Qt event loop.
- **B047:** `ReferenceModel::trackingText()` уже вміє показувати `? … (missing)` для `%(upstream:track) == [gone]`. Це стан локального cache: без prune видалена на сервері гілка може залишатися в refs/remotes і не отримати позначку. `RepoView::fetch()` передає налаштований prune у `Remote::fetch()`, де він стає `GIT_FETCH_PRUNE`; автоматичної пропозиції видалити відповідні локальні гілки в перевіреному ReferenceView немає. Потрібні надійне виявлення remote deletion, явна пропозиція cleanup та захист незлитої роботи.
- **B048:** у файлових TreeView/DoubleTreeWidget немає підключення double-click до окремого resolver. `DoubleTreeWidget` маршрутизує conflicted patch у Unified; `DiffView/FileWidget` double-click лише згортає/розгортає diff. Окремий resolver — відсутній сценарій, а не приховане готове вікно. Потрібні окремий діалог і маршрут із конфліктного файла.
- **B049:** `CommitEditor` має Abort Merge, але він знаходиться всередині окремого Commit dialog; `updateButtons()` показує його за merging state. Головний workspace не отримує потрібну постійну смугу recovery. Звичайний merge завершується Commit; Flow Continue/Abort існують у `GitFlowDialog::reload()`, їх enabled state визначається pending recovery та engine, без перевірки відсутності конфліктів для Continue на цьому рівні. Потрібне видиме керування в workspace з правильним маршрутом до власника операції й фактичним станом готовності.
- **B050:** `CommitList` обчислює лише local-only: revwalk push refs/heads, hide refs/remotes. Кольори — orange local-only і gray shared/other; окремого remote-only набору та зеленого incoming стану немає. Потрібна додаткова класифікація remote-minus-local; домовитися в реалізації про scope активної гілки/upstream відповідно до вимоги, не підміняти його наявним all-refs local-only.
- **B051:** confirmed source cause у finished handler `GitFlowDialog`: незалежно від success викликається `reload()`, `accept()` відсутній. Recovery box ховається після завершення й відкриваються звичайні controls; перебудова topic combobox викликає поточні selection callbacks, через що видима форма може стати Start. Потрібно закривати діалог після успіху без pending recovery; failure/наступну recovery phase залишати видимими. Інші діалоги перевіряти на ту саму поведінку, не вважати всіх автоматично несправними.
- **B052:** причина non-fast-forward підтверджена фактичними refs і успішним звичайним merge upstream feature перед Push. `GitFlow::prepareParentFetch()` визначає лише configured parent; після Fetch `fastForwardFetchedParent()` оновлює parent, engine інтегрує parent. Upstream feature цей шлях не узгоджує. Голий `-11` походить із libgit2 `GIT_ENONFASTFORWARD`; не subprocess signal. Потрібні узгодження/явний review upstream feature та зрозуміла помилка з безпечною наступною дією.
- **B053:** `SideBySideDiff::updateRevertButtons()` створює одну Discard-кнопку на Change block: `oldCount == 0` → ×, інакше →. `setPatch()` об'єднує суміжні '-' і '+' в один блок replacement. Тому зелений хвіст replacement сам по собі не отримує ×: для всього блоку є → біля початку. Це підтверджена семантика коду, яка пояснює можливу різницю з чистою вставкою зверху; без original patch неможливо довести точний тип нижнього span на screenshot. Окремо Stage/Unstage/Discard можуть накладатися за близьких rowY: усі мають fixed 18px, collision handling немає. Потрібно зробити межі/охоплення дії зрозумілими й перевірити screenshot case на відповідному patch, не оголошувати clipping встановленою причиною.

### B064 — Показувати відставання origin від локалі прямо в журналі

- Новий референс користувача `.reference/Screenshot_20261025_113612.png` (2026-10-25) переглянуто. Текстовий опис: мітка локальної `feature/ci-cd` стоїть на верхньому коміті; окрема мітка `origin` — на нижчому коміті. Два коміти вище origin та ребро між ними помаранчеві, історія нижче — сіра. Так прямо видно відстань між локальним tip і remote tip, а не лише лічильник біля гілки.
- Вимога: позначати розрив origin і локальної гілки в журналі за цим референсом: окремі refs на їхніх фактичних комітах і зрозуміле забарвлення outgoing ділянки. Для протилежного напрямку врахувати B050 (зелені incoming коміти); screenshot підтверджує саме локальне випередження, а не поведінку diverged histories.
- Перевірка коду: `CommitList` уже має orange local-only/gray other, але класифікує reachable від усіх local refs мінус усі remote refs; це не тотожне різниці поточної гілки та її origin upstream. `ReferenceModel::trackingText()` показує ahead/behind/diverged числа в дереві гілок — це інше місце й не заміна позначень у журналі. Потрібно звірити label placement і scope забарвлення з active branch/upstream, включно з однаковими tips і розходженням історій.
- Результат 2026-10-25: окремі refs стоять на фактичних tips, outgoing ділянка помаранчева, incoming зелена, спільна нейтральна. Scope actual HEAD/configured upstream, а не всі local мінус усі remote. CommitPublication **8 pass**, без skips; screenshots Main/History переглядаються перед передачею пакета.

### B063 — Checkout links-resolving → ci-cd: непомітна відмова через staged changes

- Репорт користувача 2026-10-25: неможливо перемкнутися з `feature/links-resolving` на `feature/ci-cd`.
- Причина конкретного випадку підтверджена: є 7 staged paths (3 Modified, 4 Added), зокрема `AGENTS.md`; цільова гілка також змінює цей файл. Native `git read-tree --dry-run -m -u HEAD refs/heads/feature/ci-cd` відмовив: `Entry 'AGENTS.md' would be overwritten by merge. Cannot merge.` Dry-run не перемикає HEAD, не переписує index/Working; його запуск потребував тимчасового index.lock. Merge/bisect session і pre-existing index.lock відсутні; ci-cd не зайнята іншим worktree.
- UI-проблема: `RepoView::checkout()` записує помилку й список conflicts лише в LogEntry, а пропозицію stash — посиланням усередині Output. Видимого діалогу відмови немає. `ReferenceView::checkout()` безумовно emit checkedOut навіть після невдалого checkout, що також не відображає реальний результат.
- Очікування: видиме пояснення, які локальні зміни блокують checkout, і явний безпечний вибір Commit / Stash та перемкнутися / Cancel. Не відкидати чи переносити незакомічені зміни мовчки; зберегти staging. `checkedOut`/selection відображають лише успіх. Робочі зміни користувача під час діагностики не чіпали.
- Результат 2026-10-25: видимий діалог із причиною/files/details і Commit Changes… / Stash and Checkout / Cancel. Commit зберігає draft/partial staging; Stash перевіряє snapshot і target повторно та лишає saved stash доступним. Сигнал checkout лише за успіху. OperationErrors **14 pass**, без skips; перевірено зміну target під час stash та збережені bytes/index. Новий пакет готується.

### B062 — Rename локальної гілки не працює з дерева гілок

- Репорт користувача 2026-10-25: Rename у гілках не працює, локальну гілку неможливо перейменувати.
- Уточнення конкретного випадку: знайдено локальну `feature/links-resolving` у робочому репозиторії користувача; read-only `symbolic-ref --short HEAD` підтвердив, що це **поточна гілка**. Отже, для цього репорту причина встановлена: `ReferenceView` забороняє Rename для `ref.isHead()`, а legacy `BranchTableModel::flags()` також не дозволяє редагування Name поточної гілки. Це UI-обмеження, не заборона Git на перейменування поточної гілки. Гілку під час діагностики не змінювали.
- Перевірка коду: ПКМ Rename у `ReferenceView::contextMenuEvent()` відкриває `configureSettings(ConfigDialog::Branches)` і `editBranch(ref.name())`, а не спеціальний `RenameBranchDialog`. Для поточної гілки дія явно вимкнена через `rename->setEnabled(!ref.isHead())` — підтверджена причина недоступності Rename на current local branch.
- Верхнє Branch → Rename Branch має інший шлях `RepoView::promptToRenameBranch()` → `RenameBranchDialog` → `git::Branch::rename()` → `git_branch_move`. У спеціальному діалозі результат rename і помилка backend ігноруються, тоді як accepted закриває діалог; можлива мовчазна відмова. Для непоточної гілки точний failure користувача ще не відтворено.
- Очікування: робоче перейменування локальної гілки без переходу в загальні налаштування, включно з поточною гілкою там, де Git дозволяє; однакова поведінка ПКМ і меню Branch, видимі помилки без передчасного закриття, актуальне дерево й tracking після успіху. Перевірити на тимчасових fixtures current/noncurrent branch, duplicate/invalid name та гілку, зайняту іншим worktree.
- Результат реалізації 2026-10-25: ПКМ відкриває спеціальний RenameBranchDialog також для current branch; stale source й backend failure показуються inline без закриття, повторення після зняття lock працює. Таблиця дозволяє current rename і повертає failure замість удаваного успіху. BranchNaming **9 pass**, 0 failed/skipped (`/tmp/git-manager-backlog-rename.txt`), включно з actual ПКМ current branch, current rename зі збереженням HEAD/tree/upstream та locked-source retry. Пакет із виправленням ще готується.

### B061 — Контекстний Ctrl+C для гілок і комітів

- Вимога користувача 2026-10-25: **Ctrl+C на гілці копіює ім'я гілки; Ctrl+C на коміті копіює ID коміту**.
- Перевірка коду: глобальна команда Edit/Copy у `MenuBar` маршрутизується до текстових редакторів і LogView; `updateCutCopyPaste()` не враховує ReferenceView/CommitList. У цих views окремого Copy shortcut/clipboard handler не знайдено. Тому наявний Ctrl+C не покриває потрібні об'єкти.
- Очікування: за фокусом у дереві гілок копіювати ім'я вибраної гілки, за фокусом у журналі — повний hash вибраного коміту. Не копіювати декоративні позначки, ahead/behind counters чи tooltip; Working Tree row без коміту не має повертати чужий ID. Зберегти стандартне копіювання виділеного тексту в редакторах. Узгодити Copy Commit ID з B060.
- Результат реалізації 2026-10-25: Edit/Copy підтримує ReferenceView і CommitList. Постійне дерево більше не перенаправляє focus у filter (popup refs зберігає focus proxy), щоб Ctrl+C після вибору branch копіював саме name. ClipboardActions **6 pass**, 0 failed/skipped (`/tmp/git-manager-backlog-clipboard.txt`): справжні Ctrl+C branch/commit і ПКМ message/full hash в обох перспективах; Main/History screenshots переглянуті (`build/verification/backlog-first/clipboard-*.png`). Пакет ще готується.

### B060 — Копіювання commit message та commit ID з журналу

- Вимога користувача 2026-10-25: у журналі додати можливість копіювати **повідомлення коміту** та **ID коміту**.
- Перевірка коду: `CommitList::contextMenuEvent()` отримує конкретний commit під курсором, але меню не має Copy Message/Copy Commit ID і не звертається до clipboard. У `DetailView` окремо вже є Copy для ID; це не забезпечує потрібну дію безпосередньо в журналі.
- Очікування: окремі пункти **Copy Commit Message** (повний текст, включно з body) та **Copy Commit ID** (повний hash) у ПКМ коміту в журналі; копіювати дані саме цільового коміту, незалежно від поточного HEAD. Доступність в обох перспективах; для Working Tree row без commit не показувати активні commit-copy дії.
- Результат реалізації 2026-10-25: Copy Commit Message і Copy Commit ID у ПКМ журналу копіюють повний message/body та повний hash саме коміту під курсором. ClipboardActions **6 pass** разом із B061 в обох перспективах, без skips; Working Tree row лишається без commit-copy actions. Пакет ще готується.

### B059 — Не працює Discard

- Репорт користувача 2026-10-25: **Discard не працює**. Конкретний вхід (toolbar, ПКМ файла чи кнопка diff) і тип вибраної зміни поки не уточнені; не вважати доведеною відмову всіх трьох шляхів.
- Уточнення користувача: **виділяє всі файли й натискає Discard, але скидається лише один**. Потрібен повний результат для всього явно вибраного набору, а не мовчазна часткова обробка.
- Read-only перевірка одразу після уточнення: у робочому репозиторії залишилися чотири untracked файли (ті самі нові файли з попереднього staged набору); tracked/index changes більше не показуються. Це підтверджує залишок нових файлів після дій користувача, але без snapshot безпосередньо перед натисканням не доводить кількість реально оброблених файлів чи автора зміни стану. Поточний код виділення `DoubleTreeWidget::selectedFiles()` збирає всі selectedRows обох списків, не лише current row; явного обмеження до одного файла тут немає. Натомість фільтрація `handlePath()` виключає Added/Untracked із modified, а force checkout HEAD не видаляє залишені нові untracked bytes. Це підтверджена прогалина для mixed selection. Перед видаленням нових файлів потрібне явне destructive confirmation, із точним переліком і збереженням сторонніх untracked.
- Перевірка коду по гарячих слідах: toolbar → `RepoView::discardSelection()` → `FileContextMenu` action `file.discard` → confirmation → `Repository::checkout()` для відібраних paths. Кнопка diff має окремий шлях `revertWorkdirBlock()` з перевіркою snapshot і власним повідомленням помилки.
- Підтверджене обмеження: `isDiscardSelectionEnabled()` допускає лише Modified/Deleted, а `FileContextMenu::handlePath()` також ігнорує Added/Renamed/Copied/Typechange/Conflicted. Для таких tracked changes дія не виконується/недоступна; untracked має окремий Remove. `discardSelection()` мовчки виходить при невідповідності guard або не знаходить enabled action, без пояснення користувачу.
- Ще один підтверджений source defect: рекурсивний `handlePath()` збирає вміст лише наявних директорій через QDir. Видалена цілком директорія вже не є `isDir()`, а exact path не має file patch — її видалені descendants не потрапляють до modified. Це пояснює відсутність Discard для вибору такого каталогу; відповідність конкретному репорту ще не встановлена.
- Потрібно відтворити actual click на тимчасовій fixture для конкретного типу змін, відновити Discard та показувати зрозумілі відмови; зберігати сторонні Working/index/untracked bytes й підтвердження перед втратою даних. Попередній зелений B037 не закриває новий репорт.
- Результат реалізації 2026-10-25: toolbar/ПКМ звичайних файлів використовують спільний DiscardWorkflow: native literal-path restore всього вибору й явне видалення вибраних нових файлів. Snapshot перевіряє HEAD, selected index records та Working hashes перед записом; stale review і native lock refusal видимі. Відновлюються deleted directories та обидві сторони rename, unborn repo підтримується. Confirmation містить точний перелік і попередження про видалення нових файлів. Сторонні Working/index/untracked зберігаються. Submodule-only лишає попередній спеціальний шлях; змішаний submodule/ordinary вибір явно відхиляється з проханням окремого review, без мовчазного часткового Discard.
- Перевірки: DiscardSelection **11 pass**, 0 failed/skipped (`/tmp/git-manager-backlog-discard.txt`), включно з actual toolbar multiselection/Cancel, mixed Modified+Added+Untracked, deleted directory, rename, unborn, stale review, index.lock і staged deletion із відтвореним untracked за тим самим path. Пакет із виправленням ще готується.

### B058 — Не працює Amend з окремої кнопки

- Репорт користувача 2026-10-24: **Amend з окремої кнопки не працює**; не плутати з checkbox Amend last commit у Commit dialog.
- Перевірка маршруту: standalone toolbar command `amend` зареєстрована через `MenuBar::mAmendCommit` і викликає `RepoView::amendCommit()` → `promptToAmend()` → legacy `AmendDialog`. Checkbox у CommitEditor має інший шлях — `RepoView::amendHead()`. Отже, окрема кнопка не відкриває чинний Commit dialog в amend mode, а використовує окрему legacy форму.
- У `amendCommit()` є silent return за невалідних HEAD/target (навіть FIXME Log errors). `promptToAmend()` захоплює commit при відкритті, а accepted callback не має QObject context; legacy `RepoView::amend()` не використовує перевірки expected HEAD/repository state з `amendHead()`. Це підтверджені відмінності/ризики, але конкретна причина користувацького «не працює» без runtime-відтворення ще не встановлена.
- Потрібно відновити працездатність окремої кнопки Amend та узгодити її з чинним сценарієм amend; помилки мають бути видимими. Перевірити actual toolbar click, відкриття й застосування amend, зміст коміту та незмінність сторонніх змін на тимчасовій fixture.
- Результат реалізації 2026-10-25: standalone Amend відкриває чинний Commit dialog із увімкненим Amend та original message; використовується той самий guarded amendHead, що й checkbox. Невідповідний Git-state показує діалог відмови, native interactive rebase маршрутизується у recovery. CommitWorkflow **8 pass**, 0 failed/skipped (`/tmp/git-manager-backlog-amend.txt`), включно з actual standalone toolbar click, actual replacement commit/index content і незмінними unstaged bytes. Пакет ще готується.

### B057 — Показувати State файла словами замість бейджика

- Вимога користувача 2026-10-24: у файловому списку **State має бути написаний словом, а не бейджиком**.
- Причина поточного вигляду підтверджена по коду: `DiffTreeModel::StatusRole` повертає однолітерні Git status codes; `ViewDelegate::paint()` перетворює їх на `Badge::Label::Type::Status` через `Badge::paint()`. Тобто бейдж — явний renderer, а не випадкова тема Qt.
- Очікування: текстові назви станів у колонці State, без однолітерних бейджів. Врахувати staging state (Staged / Unstaged / Partially Staged), конфлікти та Git-статус файла; не змішувати факт staging з Modified/Added/Deleted. Зміна presentation не повинна змінювати index чи selection; застосувати також до файлового списку Commit dialog.
- Результат 2026-10-25: State показує слова, включно з Modified, Staged та Partially staged, у колонці й tree mode. FilePresentation **4 pass**, без skips; Main/History screenshots переглянуті, Git-стан не змінюється. Новий пакет готується.

### B056 — Автоматично Stage виділені файли за командою Commit

- Вимога користувача 2026-10-24: якщо у файловому списку виділено файли й натиснуто **Commit**, ці файли мають автоматично потрапити в Stage перед комітом.
- Перевірка коду: toolbar Commit викликає `RepoView::commit()`, який лише робить `focusPanel(CommitPanel)`; на цьому вході немає staging виділених файлів. Commit dialog використовує наявний CommitEditor та окремі checkbox для зміни index, тому саме виділення зараз не виконує потрібну дію.
- Пряме уточнення користувача: **лише виділені файли потрапляють у діалог коміту**, і вони **вже позначені як staged**. Це обмеження і списку в діалозі, і фактичного складу коміту; простого staging вибору з показом/комітом усього index недостатньо.
- Очікування: команда Commit переносить актуальний вибір файлів у staging і відкриває діалог лише з цими файлами. Не stage сторонні невиділені Working changes; сторонні вже staged зміни зберегти в index і не включати до цього коміту. Помилка staging має бути видимою й не дозволяти мовчки закомітити неповний очікуваний набір. За відсутності вибору не stage всі файли неявно. Generate Message (B055) має аналізувати саме цей обмежений набір коміту.
- Результат 2026-10-25: toolbar Commit stage-ить actual selection, показує лише його із Checked state та комітить isolated HEAD+selected-index tree; стороннє staging/Working лишається. Без selection використовується чинний index із partial staging. CommitWorkflow **19 pass**, без skips; actual toolbar у Main/History, selected/unborn/amend і точні blob exclusions перевірені. Cancel зберігає staging/draft; наступний Commit застосовує актуальне виділення. Новий пакет готується.

### B055 — Генерація commit message через LLM

- Побажання користувача 2026-10-24: додати можливість використовувати LLM для генерації повідомлення коміту.
- Пряме уточнення користувача: у діалозі коміту має бути кнопка **Generate Message**, яка запускає генерацію повідомлення через LLM.
- Перевірка поточного коду: LLM/provider інтеграції в `src/` не знайдено. Окремий Commit dialog створюється в `DetailView.cpp` (objectName `WorkspaceCommitDialog`) і використовує `CommitEditor`; є `message()`/`setMessage()` та звичайна генерація тексту зі списку файлів, але не аналіз змін моделлю. Це нова можливість.
- Місце інтеграції: явна кнопка генерації в наявному Commit dialog; аналізувати snapshot змін, які справді потраплять у коміт (зокрема partial staging), а не всі Working changes. Врахувати amend і вже введену чернетку; результат доступний для перегляду/редагування перед звичайним Commit. Не робити автоматичний Commit/Push.
- Для реалізації визначити підтримувані provider/endpoint/model, спосіб зберігання credentials та налаштування prompt/мови. Конкретного провайдера користувач ще не обрав. Запит лише за явною дією; має бути зрозуміло, куди надсилається diff. Потрібні асинхронність, Cancel, зрозумілі помилки та захист чернетки від запізнілої відповіді чи зміненого staging.
- Результат 2026-10-25: Generate Message у Commit dialog, налаштовувані OpenAI-compatible endpoint/model/prompt/language, API key через env або лише поточний запит. Показано точний diff і destination; асинхронні Generate/Cancel/preview/Use Message, явна undoable заміна draft. Stale draft/index/HEAD/amend відхиляє відповідь; tokens не зберігаються. CommitWorkflow **19 pass**, без skips, включно з loopback HTTP request/cancel/late response і закриттям window під час запиту. Новий пакет готується.

### B054 — Не зберігається ширина колонок Files після restart

- Репорт користувача 2026-10-24: змінений розмір колонок файлового списку не відновлюється після перезапуску.
- Причина підтверджена по коду: stagedFiles/unstagedFiles у `DoubleTreeWidget` створюють TreeView, призначають model і порядок секцій через `moveSection`, але не зберігають/відновлюють `QHeaderView::saveState/restoreState` чи ширини секцій. `TreeView` також не має такого persistence. Наявний `saveState` у DoubleTreeWidget стосується splitter, а не header.
- Очікування: ручні ширини колонок файлових списків зберігаються та відновлюються після restart/reopen. Врахувати обидві перспективи та staged/unstaged списки; автоматичний layout не має перезаписувати ручні ширини.
- Результат 2026-10-25: ручні ширини header зберігаються окремо для Main/History та файлових списків, відновлюються після model setup без зміни порядку секцій. CommitFiles має Interactive resize. FilePresentation **4 pass**, без skips, із restart/reopen. Новий пакет готується.

### B053 — Центрування екшнів diff та напрямні шеврони

- Репорт користувача 2026-10-24, референс `.reference/report_1.png`: у центральній смузі side-by-side diff верхня виділена область містить кнопку ×, нижня виділена область — ні. Користувач запитує, чому дія є лише в одному з блоків.
- Пряме уточнення до `Screenshot_20261024_155344.png`: **екшн має бути посередині області змін по вертикалі**, а не біля її верхнього краю. Червона стрілка вказує бажаний напрям перенесення кнопки до середини області; це не вимога додаткової кнопки для нижнього фрагмента. Попереднє трактування screenshot як відсутнього нижнього × було помилковим.
- Причина поточного розташування підтверджена: `SideBySideDiff::updateRevertButtons()` для transfer і discard викликає `button->move(..., qMax(0, int(top)))`, тобто прив'язує кнопку до початку span. Потрібне вертикальне центрування екшна в області, яку він змінює.
- Остаточне уточнення користувача замінює попереднє побажання текстових `<`/`>`: напрямні дії в центральній смузі diff мають використовувати **іконки шевронів ліворуч/праворуч** у чинному монохромному стилі Lucide з палітрою теми. Чинний `updateRevertButtons()` задає `←`/`→` через `setText()`; потрібні іконки відповідного напрямку. Символ × для видалення зберігається.
- Перевірити умови доступності й розташування кнопок для відповідних span/block, зокрема видалення рядків без source; забезпечити послідовну доступність дій і зрозумілий tooltip. За одним зображенням неможливо встановити, чи це пропущена кнопка, clipping/накладання або різна семантика блоків.
- Результат реалізації 2026-10-25: Stage/Unstage/Discard вертикально центровані у видимій частині target span, включно з zero-height boundaries і довгими блоками. Напрямні кнопки використовують Lucide chevron-left/right з того самого pinned revision; × для видалення лишається. Цільові SideBySideDiff **13 pass**, без skips: 9 Stage/Unstage/Discard insertion/deletion/replacement rows, довга вставка й неможливість resize центра; screenshot `build/verification/backlog-second/centered-diff-action.png` переглянутий. Пакет із зміною ще готується.

### B052 — Незрозуміле Native result: -11 для remote-операції

- Репорт користувача 2026-10-24: застосунок показав повідомлення `Source: refs/heads/feature/ci-cd`, `Destination: refs/heads/feature/ci-cd`, `Remote: origin`, `Native result: -11`.
- Уточнення користувача: журналу в нього немає. Діагностика помилки має бути доступна в самому застосунку з можливістю скопіювати подробиці; не вимагати від користувача відсутнього журналу.
- Read-only діагностика за окремим дорученням користувача: джерело повідомлення — Push у `RepoView.cpp`, результат походить із `git_remote_push` (`Remote.cpp`). У bundled libgit2 `GIT_ENONFASTFORWARD = -11` (`dep/libgit2/libgit2/include/git2/errors.h`): це відмова non-fast-forward, **не сигнал SIGSEGV**. Попереднє припущення про subprocess crash спростоване. Потрібне зрозуміле пояснення розходження історій замість голого коду; force push не пропонувати як автоматичне виправлення.
- Прямі вимоги користувача: (1) описова, зрозуміла помилка замість внутрішнього коду; (2) конкретна пропозиція виправлення, що відповідає фактичному стану історій, із явною дією користувача.
- Важливе уточнення сценарію: користувач увімкнув **Fetch changes before integrate**, виконав інтеграцію, але наступний Push отримав non-fast-forward. Під час майбутньої діагностики перевірити, що Fetch справді виконався, які refs оновив, що саме інтегрувалося (configured parent чи upstream поточної feature), чи включено remote feature tip у локальну історію та чи змінювався remote між Fetch і Push. Це напрями перевірки, а не встановлені причини. UI має пояснювати охоплення Fetch/Integrate й пропонувати безпечне узгодження з фактичним push destination; не видавати виконаний Fetch за гарантію можливості Push.
- Пошук наявних записів: user journal і coredumpctl містять ранковий crash B046 о 10:10, але окремого запису Push після 10:11 для `_COMM=git-manager` немає. У `~/.local/share/Git Manager` знайдено лише `user.dic`, файлового журналу операції не знайдено; LogModel/RemoteCallbacks утримують діагностику в пам'яті. Фактичні local/remote refs у користувацькому репозиторії не перевіряли.
- Повідомлення має зрозуміло називати операцію, причину відмови/аварії та відомий фактичний результат, а не залишати користувачеві лише внутрішній числовий код і refs. Не стверджувати успіх чи незмінність remote без перевірки.
- Підтверджений сценарій: чиста `feature/ci-cd` містила merge configured parent, але не містила чотирьох комітів remote feature. Після свіжого Fetch звичайний merge remote feature завершився без конфліктів; Push без force успішний. Причина розходження підтверджена: чинний Fetch+Integrate інтегрує parent, але не upstream самої feature.
- Потрібне виправлення: враховувати розходження з upstream поточної feature у сценарії Fetch+Integrate, пропонувати безпечне узгодження історій і показувати зрозумілу причину та дію для non-fast-forward. Успішна інтеграція parent не має приховувати невирішене розходження з push destination.
- Результат 2026-10-25: Fetch+Integrate спочатку узгоджує fetched upstream feature, потім configured parent; конфлікт першого кроку має durable reopen/Continue/Abort. Небезпечний published Rebase відмовляє з пропозицією Merge. Push non-fast-forward пояснює причину й пропонує Fetch Remote for Review. GitFlow та GitFlowSequentialRecovery пройшли без skips; точні ancestry/content/remote та відмова без local ref changes перевірені. Новий пакет готується.
