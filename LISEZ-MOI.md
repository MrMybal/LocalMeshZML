# LocalMeshZML — application native

Ouvrir `LocalMeshZML.exe` sous Windows, ou `LocalMeshZML.sh` sous Linux.
L’interface utilise CyUI, le protocole CyToolsCore C++ et des exécutables ZML natifs.
**Aucun Python ni PyTorch n’est nécessaire au fonctionnement.** Le moteur original
`localmesh-engine_zml` reste dans son dépôt, sans modification.

Les calculs fonctionnent en priorité basse, sur deux processeurs logiques au
maximum et une seule tâche à la fois. Windows limite aussi l’arbre de processus
à 5 % de CPU et 16 Gio de mémoire engagée. Le traitement s’arrête si la mémoire
disponible devient trop faible. Ces limites CPU ne plafonnent pas le GPU : les
validations pendant l’utilisation du PC emploient le backend CPU.

Cette version 0.1.0 expérimentale porte le chemin une photo : détourage BiRefNet,
DINOv3, diffusion structure/forme/texture, VAE, UV xatlas, matériaux et export GLB.
La fusion quatre vues, les cascades max/extreme, la reprojection photo, le transfert
des normales et la retopologie quadrangulaire restent à porter. Ces fonctions
ne sont pas proposées comme disponibles. La parité numérique et la qualité finale
avec le moteur original restent à mesurer.

**Modèles** : l’onglet Models utilise le service externe CyModelHub via le client
natif de CyToolsCore. Sélectionner son exécutable si nécessaire, accepter les
licences des modèles puis lancer « Download and prepare model pack ». Le catalogue
fixe révision, taille et SHA-256 ; les téléchargements sont reprenables et les
conversions sont natives. Les modèles existants sont enregistrés sans déplacement.
DINOv3 nécessite l’accès approuvé par Hugging Face ou un fichier local déjà vérifié.
Le token facultatif reste en mémoire. Aucun poids ni token n’est inclus dans les
archives de distribution. Dans le dépôt local de développement Windows, les dix
fichiers des trois paliers sont déjà installés et configurés.

**Runtime ZML** : les cinq probes Windows ont été compilées avec le fork `zml_win`
et sont installées dans `runtime/zml`. Le runtime local est configuré sur CPU pour
permettre de travailler sur le PC pendant les validations ; l’ancienne configuration
CUDA est conservée dans `data/reports/zml-runtime-gpu-before-background.json`.
L’onglet permet d’importer une configuration, choisir CPU/CUDA/ROCm/Vulkan, les
poids préparés, le descripteur du pipeline et les plugins natifs. Chaque worker
vérifie son placement effectif ; un fichier manquant ou un mauvais périphérique
arrête le traitement. Un premier résultat réel draft sur CPU est exporté et vérifié
sous Windows : samouraï, 36 089 triangles, GLB sans erreur ni avertissement Khronos.
Les inférences puis la finition reprise depuis leur sauvegarde sont documentées
dans `app/Docs/Validation.md`. La qualité et la parité avec le moteur original
restent à évaluer sur davantage d’images.

**Générer** : choisir une photo, un palier, une graine et lancer. Les réglages avancés
permettent les étapes/guidages, l’atlas, l’échelle réelle et l’OBJ quadrangulaire.
La réduction du GLB vise 50 000 triangles par défaut ; zéro conserve la surface
complète. L’OBJ conserve les quads d’origine indépendamment de cette réduction.
Les surfaces denses ou entrecroisées passent par une reconstruction voxel à 256
cellules avant réduction ; les détails ou espaces plus fins peuvent être fusionnés.
Le GLB terminé s’ouvre dans la vue 3D. Orbite : glisser gauche ; zoom : molette ;
translation : milieu ; déplacement : WASD/ZQSD ; cadrage : F ; pivot : double clic.
Les scènes et l’exposition règlent l’aperçu. Export result copie les résultats vers
le dossier choisi. Les journaux sont sélectionnables et entièrement copiables.

**Options** : français/anglais, cinq thèmes, taille du texte, licences, sauvegarde
et chargement de configurations JSON versionnées, autosave facultative et serveur
MCP/HTTP local. Charger une configuration ne lance aucun calcul.

**Linux** : l’application, la CLI et les cinq workers ZML CPU sont compilés pour
Ubuntu x64 (glibc 2.39). Les 99 contrôles natifs et les 24 essais de modèles réels
passent, comme sous Windows. La vue 3D française affiche le GLB du samouraï dans
les deux systèmes. L’archive Linux comprend le runtime CPU et ses fichiers de
chargement relocalisables. Les poids restent à installer séparément.
Une génération complète depuis une photo n’a pas été validée sous Linux : la VM
de 8 Gio ne satisfait pas la réserve mémoire de production. Les essais de modèles
emploient de petits tenseurs ; ils ne démontrent pas la parité de qualité finale.

**CLI et IA** : `LocalMeshZML-cli.exe --cli describe`,
`LocalMeshZML-cli.exe --mcp` (stdio) ou service local depuis Options.
Les sessions IA/CLI sont temporaires : exporter le résultat avant FinishTask.
L’interface conserve ses résultats dans `data/`.

Construction et état : [construction](app/Docs/Build.md),
[architecture](app/Docs/Architecture.md), [couverture](app/Docs/CapabilityCoverage.md),
[validation](app/Docs/Validation.md). Sources C++ dans `app/` ; binaires dans la racine ;
modèles/configurations/résultats dans `data/` ; compilations et paquets dans `runtime/`.
