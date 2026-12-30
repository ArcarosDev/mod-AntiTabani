-- Review only. Uses observed matches, not the complete match history of a realm.
WITH pairs AS (
 SELECT *, LEAST(winner,loser) AS a, GREATEST(winner,loser) AS b
 FROM antitabani_matches WHERE observed >= CURRENT_TIMESTAMP - INTERVAL 24 HOUR
), series AS (
 SELECT *, LAG(winner) OVER (PARTITION BY bracket,a,b ORDER BY id) AS previous_winner,
 IF(winner=a,rating_w,rating_l) AS rating_a, IF(winner=b,rating_w,rating_l) AS rating_b
 FROM pairs
)
SELECT bracket,a,b,COUNT(*) AS matches_played,SUM(winner=a) AS a_wins,SUM(winner=b) AS b_wins,
 SUM(winner<>previous_winner) AS winner_switches,SUM(damage=0 AND healing=0) AS no_activity,
 ROUND(AVG(healing)) AS avg_healing, ROUND(AVG(damage)) AS avg_damage,
 MIN(rating_a) AS min_rating_a, MAX(rating_a) AS max_rating_a,
 MIN(rating_b) AS min_rating_b, MAX(rating_b) AS max_rating_b,
 ROUND(AVG(elapsed_ms)/1000) AS avg_elapsed_seconds
FROM series GROUP BY bracket,a,b HAVING COUNT(*) >= 4
ORDER BY matches_played DESC;
