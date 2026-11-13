# Git Manager

## Мета і стан

Розвинути наявний open-source Git-клієнт до функціональності та зручності, максимально близьких до референсів SmartGit. Пріоритет — робочі Git-сценарії, а також щільний багатопанельний інтерфейс.

Обрана основа — [Gittyup](https://github.com/Murmele/Gittyup), C++17 / Qt 6 / libgit2, ліцензія MIT. Вихідний код upstream розміщений безпосередньо в корені цього проєкту. Доробки призначені для особистого використання без розповсюдження; основна платформа — Linux. Не повертатися до вибору основи без нової вказівки користувача.

## Структура й локальні файли

- `src/` — код застосунку; `src/ui/`, `src/dialogs/`, `src/editor/` — інтерфейс; `src/git/` — інтеграція з Git.
- `dep/` — залежності, зокрема Git submodules; `test/` — тести Qt; `rsrc/` і `l10n/` — ресурси та переклади.
- Ігнорувати все, що починається з `.` у корені, з явними винятками в `.gitignore` для потрібних файлів репозиторію. При додаванні нової прихованої конфігурації перевіряти, чи потрібен виняток.
- Git Flow розвивається через `src/git/GitFlow.*` та `src/ui/GitFlowDialog.*`, engine — git-flow-next. Потрібні Full і Light, власні префікси й remote; Light має одну основну гілку й feature-гілки.
- Recovery визначати за журналом engine, не за HEAD. Зберігати власні finish options до запуску й повторювати локальні no-push/no-pushtag/keepremote/no-fetch на Continue. Support у референсі довготривала й не має Finish; старт має підтримувати вибір тега/коміту. Деталі та тести — у `docs/DEVELOPMENT.md`.
- Discover явно виключений користувачем. Решту нових референсів враховувати; перед UI-змінами оновлювати inventory `.reference/`.
- Іконки можна брати зі стандартних безкоштовних пакетів; користувач віддає перевагу монохромним. Використовувати єдиний стиль і палітру поточної теми, зберігати ліцензію набору.
- За останнім уточненням користувача B020 іконки підняті в пріоритеті, попереднє «наостанок» відкликане. Змінювати тільки Stage, Unstage, History Perspective, усі adaptive/advanced Git Flow, Rebase, Merge та Amend Commit; решту іконок не перегенеровувати.
- Не показувати блок Remote з GitHub/Bitbucket/Beanstalk/GitLab/Gitea у панелі репозиторіїв — прибрано за прямою вказівкою користувача. Remote-гілки конкретного репозиторію залишаються в навігації гілок.
- Не показувати верхню смугу вкладок репозиторіїв; перемикання лишається зліва. Повідомлення коміту — лише в окремому діалозі за Commit, без inline composer у головному вікні. Перевикористання функцій Gittyup вітається; фотографічна копія референсу не потрібна.
- Фільтр імені/шляху не має займати окремий рядок: він у заголовку списку файлів. Блок метаданих історичного коміту прихований у Main, доступний праворуч у History, включно з loading і перемиканням перспектив без зміни selection.
- Ліва колонка репозиторіїв І гілок потрібна в обох перспективах. Успадковане AutoHideRepoSiderbar не застосовувати: після об'єднання навігації воно ховало обидві панелі при double-click. Legacy zero-width outerSplitter без явного navigationVisible відновлюється; навмисне приховування зберігається окремо для кожної перспективи.
- У конфігурації toolbar підтримувати гнучкий spacer між командами; він забирає вільну ширину й притискає наступні команди вправо. За новою вказівкою 2026-10-25 іконка застосунку — наданий користувачем PNG `rsrc/git-manager.png`, включно з launcher у `.deb`; command/toolbar Lucide icons не змінювати.
- Поточні підтримувані мови — українська й англійська. Реєстр і каталоги мають дозволяти додавати інші мови без бінарного перемикача. Неперекладені рядки чесно лишати unfinished з англійським fallback.
- Ціль не завершена, доки користувач явно не схвалить реалізацію після особистої перевірки. Доставляти збірку як встановлюваний Ubuntu `.deb` із ярликом і включеним Git Flow engine, а не лише командою запуску. Коли пакет придатний для перевірки, одразу надати файл і перелік готових сценаріїв. Зелені тести не замінюють схвалення користувача.
- Останній переданий пакет — **0.9.16** (B096, центральна смуга повнорозмірного diff як у головному вікні); 0.9.4 схвалений користувачем перед новими репортами. Попередні цільові 0.3 та 0.5 відкликані; доставляти пакет для особистої перевірки й перевіряти GitHub Actions.
- Уточнення B095: подвійний клік по зміненому файлу відкриває окреме розгорнуте вікно diff з редагуванням Working. Inline edit у головній панелі не відповідає запиту користувача.
- Уточнення B096: центр повнорозмірного diff має використовувати ту саму смугу з кольоровими зв'язками, що й головний diff, замість простого поділу редакторів.
- Правило версій 2026-10-25: надалі не додавати пакетні суфікси `-1`, `-2` тощо. Наступні збірки розрізняти останньою цифрою версії застосунку (наприклад, 0.9.2 → 0.9.3), пакет має ту саму версію без окремої числової revision. Поточний уже переданий пакет 0.9.2-1 не перебудовувати й не перейменовувати заднім числом; при наступному випуску прибрати додавання revision у CMake/packaging.
- Локалізація не входить у поточну ціль. Реєстр мов залишити розширюваним із en/uk; наповнення перекладів відкладене за вказівкою користувача. Не витрачати на нього ітерації функціонального розвитку.
- Нова вказівка 2026-10-23 скасовує попереднє збереження Plugins: видалити plugin framework/UI, корисні whitespace/line-length checks зробити вбудованими. External Diff і External Merge також прибрати за прямою вказівкою; вбудований Conflict Solver зберегти. Support Us/Donate прибрати.
- Після зауваження користувача пріоритет — щоденний Git Flow за новими референсами, Discard, зрозумілі кнопки/меню, файлові фільтри в header, стабільна конфігурація й власний About. Нових другорядних сценаріїв до завершення цих правок не починати. Поточні зауваження й статуси B036–B044 записані в `docs/BACKLOG.md`.
- На повторюваних доведених прийомах створювати/оновлювати вузькі skills і цей файл за прямим дорученням користувача. Локальний skill: `~/.codex/skills/git-manager-dev/SKILL.md`; він описує Qt workspace, Flow-перевірки й особливості Linux-збирання.

## Збирання та перевірки

- Залежності: CMake >= 3.19, компілятор C++17, Qt >= 6.4 з модулями Core5Compat, Concurrent, DBus, Network, Svg, Widgets, Test та LinguistTools; OpenSSL і libssh2 або їх bundled-версії.
- Підготовка: `git submodule update --init --depth 1`; рекурсивне завантаження тестових залежностей OpenSSL не потрібне для системного OpenSSL.
- Git Flow engine: `bash scripts/setup-git-flow.sh`; зафіксований git-flow-next 2.1.0 встановлюється в `build/tools/` з перевіркою checksum.
- Конфігурація: `cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release -DUSE_SYSTEM_GIT=ON`.
- Збирання: `cmake --build build/release --parallel 2`.
- CMake target застосунку називається `gittyup`, output — `git-manager`. Не використовуйте `--target git-manager`: Make може залишити старий binary без relink. `package-ubuntu.sh` перед staging збирає target `gittyup`, який залежить від indexer/relauncher; тести для пакування не збираються. Версія пакета береться з генерованого `DebianVersion.txt`, prerelease має `~` для коректного порядку оновлень.
- Запуск після успішного збирання: `build/release/git-manager`.
- Збирання тестів: `cmake --build build/release --target check_build --parallel 2`, запуск: `ctest --test-dir build/release --output-on-failure`. Qt-тести використовують offscreen; глобальні налаштування змінюють лише окремо ввімкнені `GITTYUP_CI_TESTS`.
- Скорочення цих команд — `bash scripts/dev.sh configure|build|test|run|package`. Без git-flow-next Flow integration-тести пропускаються; пропуски не є доказом готовності. Повний upstream-набір містить branches_panel/referencelist із публічною GitHub-фікстурою; обмежений мережевий sandbox не доводить їхню несправність.
- Для локального sysroot без sudo, QObject lifetime панелей і screenshot QA дивитися `docs/DEVELOPMENT.md`. Не переносити локальні `.deb`, binary чи абсолютні include paths у код застосунку.
- Пакет: `bash scripts/dev.sh package [version]`; перед передачею виконати `bash scripts/dev.sh verify-package build/packages/<package>.deb`. Верифікація не встановлює пакет, ізолює XDG/DBus та перевіряє engine, desktop launcher, runtime libraries і запуск.
- Це команди з конфігурації upstream; не стверджувати, що локальне збирання чи тести пройшли, без фактичного результату.

## Референси

- `.reference/Screenshot_20261022_104513.png`: основний робочий екран SmartGit — репозиторії та гілки ліворуч, змінені файли зверху, side-by-side diff посередині, журнал комітів унизу.
- `.reference/Screenshot_20261022_104710.png`: екран історії — граф комітів у центрі, повідомлення коміту й файли праворуч, diff унизу.
- Перед змінами інтерфейсу переглядати відповідні зображення. Зберігати оригінали референсів.
- Скриншоти показують компонування та доступні команди, але не доводять їхню точну поведінку. Неперевірені деталі позначати як припущення.

## Орієнтири функціональності

- Кілька локальних репозиторіїв із групуванням; локальні та віддалені гілки, поточна гілка, stash.
- Список файлів із Git-статусами, шляхами та фільтром; stage/unstage і створення коміту з amend.
- Порівняння index та working tree; unified і side-by-side diff, контекст і навігація між змінами.
- Історія з графом гілок, мітками refs, автором, датою та переглядом файлів вибраного коміту.
- Fetch/pull/push, робота з гілками, merge/rebase, stash/apply; blame як подальший напрям.
- Панелі зі змінюваними розмірами, компактні таблиці, клавіатурна навігація та зрозуміле відображення вибору.

Це орієнтири для розвитку, а не твердження про вже реалізовані можливості. Повний перелік прогалин і перевірок вести в `docs/SMARTGIT-PARITY.md`; не звужувати мету до найлегших пунктів.

## Вибір основи та розробка

- Перед вибором перевірити актуальний стан кандидатів у їхніх офіційних репозиторіях: ліцензію, підтримку Linux, активність, стек, збирання та розширюваність.
- Порівнювати кандидатів із референсами за конкретними сценаріями; розрізняти готове, часткове та відсутнє. Рекомендацію обґрунтовувати обсягом доробок і супроводу.
- Після вибору дотримуватися архітектури, правил і команд перевірки upstream-проєкту; оновити цей файл фактичними командами запуску та тестування.
- Реалізовувати завершені сценарії з реальним Git, а не лише візуальні заглушки. Відображати помилки операцій і оновлювати стан після змін.
- Усі фактичні операційні помилки показувати діалогом, включно з preflight та фоновими операціями; одного запису Output або inline label недостатньо. Використовувати спільний error sink; спеціалізовані recovery dialogs позначають оброблену помилку, щоб не створювати дубль. Штатний Cancel не є помилкою; validation під час введення не створює popup.
- Публікуючи нову гілку через CLI, явно налаштовувати upstream (`git push --set-upstream origin <branch>`), якщо його немає. Наявність однойменної remote branch сама не створює tracking config. Не використовувати робочі репозиторії як fixtures; явне виправлення користувацького tracking config — окремий ремонт, без зміни комітів/Index/Working.
- Перевіряти операції, що змінюють Git-стан, на тимчасових тестових репозиторіях. Не використовувати робочі репозиторії користувача як тестові дані.
- Не переносити в код або фікстури приватні шляхи, remote URL чи вміст файлів зі скриншотів.
- Для змін інтерфейсу перевіряти обидва компонування з референсів. Для Git-логіки перевіряти відповідні переходи стану.
- Власні QWidget можуть отримати child focus/updateRequest під час базового QWidget destructor, коли derived members вже знищено: у destructor від’єднувати callbacks до цих members. Перевіряти закриття видимого diff з фокусом у тексті. RepositoryNotifier може пережити закриту вкладку: connect із lambda, що захоплює UI, має містити QObject context. Перевіряти закриття й повторне відкриття того самого repository handle, а також наступний staging/refresh; деталі в `docs/DEVELOPMENT.md`.
- `git_patch_from_buffers` позичає пам'ять: утримувати обидва QByteArray в git::Patch. Display context/Ignore WS не мають змінювати patch для staging. При типовому side-by-side перевіряти untracked text, binary/image та доступність conflict solver; деталі в `docs/DEVELOPMENT.md` і skill git-manager-dev.
- Під час вибору файла завантажувати лише активний renderer: приховані Blame/Unified спричиняли фрізи. Selection для diff канонізувати до column 0; робоче порівняння обмежувати literal pathspec вибраного файла. Користувач дозволив read-only профілювання навігації на цьому репозиторії; переходи Git-стану й далі перевіряти на тимчасових фікстурах. Команда та перевірки незмінності — в `docs/DEVELOPMENT.md`.
- У side-by-side не додавати порожні рядки для вертикального вирівнювання: користувач явно прибрав такий padding. Кожна сторона має власні visible/boundary mappings; прокрутку пов'язувати через source correspondence, а не однакове scrollbar value. Реальні порожні рядки файлів зберігати. У toolbar — одна кнопка переходу в протилежну перспективу; Search має бути звичайною конфігурованою командою.
- Центр side-by-side не перетягується: рівні половини, звичайний cursor на смузі та pointer над кнопками. Stage/Unstage/Discard розташовуються біля target side/span; стрілка показує напрям перенесення, × — видалення рядків без source. Tooltip має називати конкретну Git-дію.
- Зовнішні scrollbars diff — тонкі, номери між ними й кодом, дзеркально. Не переносити scrollbar через RTL усього QPlainTextEdit: це змінює горизонтальний offset тексту. Видимий зовнішній QScrollBar синхронізований із native range/value/pageStep; native вертикальний scrollbar прихований, код лишається LTR.
- Main має 4 секції root splitter, History — 3; Output не повинен використовувати двоелементний setSizes. Maximize керується MainWindow через реальні ancestors, відновлюється перед зміною вкладки/перспективи й не записує тимчасову геометрію. Перевіряти focus 7 команд у двох перспективах (Commit — діалог), maximize 6 вбудованих панелей, доступну площу, reset і reopen; подробиці в `docs/DEVELOPMENT.md`.
- Спілкуватися з користувачем українською, якщо він не попросить інакше.
- Для звичайних правок використовувати патчі та наявні інструменти; Python не запускати без потреби за прямою вказівкою користувача.
- Згадка про генерацію Codex належить README. Не додавати AI-generated коментарів у код чи позначок/підписів AI у повідомлення комітів.
- Користувач просить не затягувати роботу тестами: запускати цільові перевірки значущих Git-записів, втрати даних та зміненої поведінки; не повторювати повні набори заради косметичних правок.
- Уточнення користувача 2026-10-25: нові репорти записувати в `docs/BACKLOG.md` **і одразу запускати виконавця**, а не обмежуватися записом. Працювати оркестратором: головний агент high, субагенти medium; головний перевіряє їхні результати й централізовано запускає збірку/тести після freeze. Розділяти області змін; не запускати кілька build одночасно.
- Документація — у найостаннішу чергу, після виправлення, цільових перевірок і доставки пакета. Не затримувати видачу готової збірки заради документації.
- Комітити час від часу завершені перевірені етапи окремими логічними комітами; не накопичувати всі доробки до фіналу. Під час паралельної роботи не комітити неповний набір залежностей, який не збирається самостійно.
- Постійна панель гілок — одне дерево Local Branches / окремі remotes / Tags зі збереженими Lucide icons; вкладки залишаються лише у popup-виборі refs. Один фільтр шукає наскрізно в усіх трьох типах і вкладених шляхах.
- Legacy Show Tree View, single-tree renderer TreeWidget/ColumnView та ViewMode перемикач видалені за вказівкою користувача. Не повертати їх. DoubleTreeWidget залишається основним файловим workspace; його список/дерево файлів, TreeModel фільтра історії та дерево гілок — окремі чинні компоненти.
- Групи репозиторіїв — settings-only bookmarks. У filtered sidebar дії прив'язувати до normalized path, не proxy row; після queued rebuild від currentChanged повторно обирати активний repo вже в новій моделі. Згортання під час фільтра не перезаписує збережену геометрію. Selective stash має ізолювати і working tree, і index-parent tree від чужого staging; native apply --index поверх unrelated dirty partial staging може відмовити. Деталі й цільові fixtures — у DEVELOPMENT та git-manager-dev skill.
- Постійне дерево також показує всі stash newest-first; мутації захоплюють OID і повторно визначають індекс, Drop — після підтвердження. Expander у persistent заголовку прихований і вимкнений; клік заголовка не згортає дерево.
- Меню Local використовує реальні selected-file дії штатного FileContextMenu. Верхній Tools прибраний; Options знаходиться в Edit. Compact Mode в ПКМ toolbar використовує той самий `toolbar/textBelowIcons`, що й Configure Toolbar.
- Для ПКМ toolbar враховувати обидва способи прив'язки dropdown: `QToolButton::menu()` і `defaultAction()->menu()`. Не дублювати Flow menu через обидва API: це може зламати зв'язок primary action з видимим підписом. Перевіряти справжній ПКМ та primary click разом.
- Необов’язковий launcher shortcut має стандартне ім’я `gm` і один рядок у General з Apply. Власні name/path зберігати; введення тексту не повинно встановлювати shortcut чи змінювати preferences.
- Частковий Stage/Unstage має застосовувати canonical snapshot, незалежний від display context/Ignore WS; перевіряти raw Working і clean filters для Stage, але не переписувати Working для Unstage. EOF metadata не ділить логічний блок. Binary attributes мають захищати backend, а не лише UI.
- Undo Last Commit має семантику mixed reset зі збереженням Working/untracked bytes; staged-only edits зберігати окремим standalone index backup. При prepared update-ref поточної гілки не створювати власний HEAD.lock — Git бере його сам; повторно перевірити symbolic HEAD після prepare. Подробиці транзакції та recovery — у `docs/DEVELOPMENT.md`.
- Native Step не переписує reviewed Reword/Squash/Fixup на Edit: зупиняє завершену групу через session-bound break checkpoint. Після dirty refusal повторно використовувати валідний pending break. Amend у break не виправляє native post-rewrite mappings: retarget лише matching baseline targets зі збереженими raw parents; replacement intent записати перед journal update для reopen/retry. Докладніше й цільові fixtures — у `docs/DEVELOPMENT.md`.
- Після native CLI resolution cached libgit2 index може ще містити конфлікти: перед завершенням owned subtree Commit використовувати checked Index::reload(), перевіряти actual committed blobs, не лише Working. Abort guard має diff --no-renames, щоб staged outside→inside rename не приховав source deletion. Try Commit metadata прив'язувати до екземпляра BISECT_START, а не лише однакових bounds/log. Деталі R11 — у `docs/DEVELOPMENT.md`.
- Screenshot після hide/perspective switch робити після root splitter relayout: hidden child size має бути 0, visible children покривають площу з handle gaps. Рівність геометрії лише nested Files/Details може пройти на старих розмірах і дати misleading blank screenshot.
- Native interactive rebase визначати за worktree `rebase-merge/interactive`; UI Commit/Continue/Abort маршрутизувати через InteractiveRebaseDialog, не libgit2 sequencer. Автоматичний Push під час rebase заборонений. Raw parent commit відрізняє shallow boundary від справжнього root. Перед replay/reset перевіряти untracked/ignored collisions із проміжними/цільовими деревами, не забороняти сторонній ignored build/. При відсутньому private manifest зберігати native Abort. Subtree й interactive start не запускаються поверх BISECT_START; bisect використовує --no-checkout та guarded матеріалізацію кандидатів. Деталі й fixtures — у DEVELOPMENT.
- Наявність запису Index — окремий від тексту стан. У Index Editor він бере участь у native Scintilla Undo/Redo через container undo tokens; порожній файл не дорівнює видаленому entry. Не визначати presence лише за text-change/savepoint.
- Named libgit2 remote може виконувати passive/opportunistic configured refspec updates навіть із явними refspecs. History commands використовують transient anonymous remote без configured mappings, із тим самим resolved URL/auth callbacks; звичайний Fetch лишається штатним. Очікувані raw URL/fetch mappings перед їх доповненням звіряються під config lock; перевіряти `insteadOf` і custom mappings у локальні гілки.
- Не відсікати пошук коміту за датою: ancestry й топологічний порядок можуть не відповідати timestamps (успадкований Gittyup bug, R9). Для root markers читати raw commit header: libgit2 parentcount теж застосовує shallow grafts. Discovery cache враховує shallow bytes, Watcher стежить за shallow; metadata-only reset не має повторно вибирати HEAD у графі. Native pretty show/log NUL — `%x00`, for-each-ref — `%00`; fresh alternate read-tree index потребує refresh перед diff-files. Split Abort готує лише власні literal paths перед штатним native Abort, не використовує generic force reset/removal. Перевірені деталі — у DEVELOPMENT та skill references/native-workflows.md.
