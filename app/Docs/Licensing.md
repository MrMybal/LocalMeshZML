# Licence et redistribution

CyToolsCore 0.10.1 est distribué sous MIT ; le texte applicable est [LICENSE](../LICENSE).
Le SDK peut être intégré, modifié et redistribué dans un Tool ou un plugin commercial
sans imposer MIT au code propre du produit. Conserver le texte MIT et la mention
Copyright (c) 2026 Cyberalien dans toute copie ou portion substantielle du SDK,
y compris les sources et templates repris. Le scaffold ajoute automatiquement
LICENSE-CyToolsCore.txt ; conserver ce fichier dans la distribution du Tool.

Les dépendances, composants incorporés et poids de modèles conservent leurs propres
licences. MIT ne remplace pas leurs obligations ni les conditions Unreal/Fab.
Le changement ne retire pas les droits des copies antérieures distribuées sous GPL.

Pour migrer une distribution existante, installer le wheel officiel 0.10.1 ou ultérieur,
reconstruire les bundles et conserver les notices des composants. Modifier seulement
la licence du dépôt ne met pas à jour un ancien wheel, un ZIP ou un runtime installé.
Pour Unreal, utiliser CyUEMCPSDK 0.1.8 ou ultérieur et Docs/UpdateAssistantRuntime.md.
Ne pas modifier une installation partagée active.

## Dépôts sources

- CyToolsCore: https://github.com/MrMybal/CyToolsCore
- CyUEMCPSDK: https://github.com/MrMybal/CyUEMCPSDK

Les dépôts fournissent les sources et les instructions d’intégration. Conserver les
textes complets des licences livrées avec chaque composant ; les liens ne les remplacent pas.

Pour mettre à jour un produit déjà intégré, suivre [UpdateExistingProducts.md](UpdateExistingProducts.md).

## Client CyModelHub (0.13.0)

Le client C++ incorporé est MIT, avec notices et lien source dans
`LICENCES/CyModelHub-Client-*.txt` et provenance sous `Native/vendor/CyModelHub/`.
Seuls les fichiers MIT autorisés sont copiés/compilés. Le service, l'interface et les
outils CyModelHub sont GPL-3.0-only et restent des programmes externes optionnels,
non distribués dans le Core. Les poids et les licences des moteurs restent distincts.
